// STYM2149 — pluginui: box of the step commands (CMD row of the Piano Roll)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/CmdBox.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "gemui/Menu.h"
#include "ymengine/Pitch.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Font;
using ymengine::SeqCmd;

namespace {

// Margins of the alert boxes (Alert.cpp): text of 16 px, paragraph followed by 16 px, buttons 18 px below, 14 px apart.
constexpr int kPadX = 32, kPadY = 24, kParagraphGap = 16, kButtonsGap = 18, kButtonSpacing = 14;
// Rows: vertical gap between them, gap between their columns (check box and name, code, slider, value, button), and
// the slider's fixed width (px).
constexpr int kRowGap = 10, kColGap = 12, kSliderW = 208;

// Form of a row: one slider and a decimal field; a slide adds its Up/Down button, its slider and field giving the
// speed from 0 to 15 (24/10/2026; before: one slider over xy from 0 to 255 and a hexadecimal field).
// Channel: A, B or C; Db: 0-12 shown -12 to +12 dB; Master: 0-40 shown -80 to 0 dB, Side: 0-20 shown
// -40 to 0 dB, Mix: 0-3 shown DMA or YM+DMA; Depth: 0-30 shown -15 to +15, Cents: 0-200 shown -100 to +100
// cents.
enum class Form { Number, Slide, Channel, Db, Master, Side, Mix, Depth, Cents, Strum, VolMode };
struct Kind {
    const char* label;  // name next to the check box
    const char* tip;    // tooltip of the check box and the slider
    int min, max;  // of the slider
    Form form = Form::Number;
};
// Rows in the order of CmdBox::kOrder.
constexpr std::array<Kind, CmdBox::kOrder.size()> kKinds = {{
    {"Sync Mark", "Sync Mark (Zxx): silent mark written in the SNDH export for a demo", 0, 255},
    {"Volume Slide",
     "Volume Slide (Axy) of an older project: the volume goes up or down this many quarter steps per replay tick; 0 "
     "stops it. The Slide of the VOL cell replaces it",
     0, 15, Form::Slide},
    {"Buzzer Slide",
     "Buzzer Slide (Bxy): the envelope goes up or down this many 1/16 semitones per replay tick; 0 stops it", 0, 15,
     Form::Slide},
    {"Noise Slide",
     "Noise Slide (Nxy): the noise goes up or down this many quarter period steps per replay tick; 0 stops it", 0, 15,
     Form::Slide},
    {"Digidrum Channel",
     "Digidrum Channel (Hxx, 3-channel modes): the ST channel, A, B or C, that the Digidrum track of the chip takes "
     "from this step on, until the next one or Play; a Digidrum with a channel of its own keeps it",
     0, ymengine::kDigiChannelCmdMax, Form::Channel},
    {"STE bass",
     "STE Bass (bxx): the bass of the STE output, -12 to +12 dB, from this step on until the next one, Play or a new "
     "setting; with the STE output chain",
     0, ymengine::kSteToneCmdMax, Form::Db},
    {"STE treble",
     "STE Treble (txx): the treble of the STE output, -12 to +12 dB, from this step on until the next one, Play or a "
     "new setting; with the STE output chain",
     0, ymengine::kSteToneCmdMax, Form::Db},
    {"STE volume",
     "STE Volume (gxx): the master volume of the STE's LMC1992, -80 to 0 dB, on the YM and the DMA sound, from this "
     "step on until the next one or Play; with Computer STE and the STE output chain, 3-channel modes",
     0, ymengine::kLmcMasterMax, Form::Master},
    {"STE left",
     "STE Left (lxx): the left volume of the STE's LMC1992, -40 to 0 dB, from this step on until the next one or "
     "Play; with Computer STE and the STE output chain, 3-channel modes",
     0, ymengine::kLmcSideMax, Form::Side},
    {"STE right",
     "STE Right (rxx): the right volume of the STE's LMC1992, -40 to 0 dB, from this step on until the next one or "
     "Play; with Computer STE and the STE output chain, 3-channel modes",
     0, ymengine::kLmcSideMax, Form::Side},
    {"STE mix",
     "STE Mix (mxx): the input of the STE's LMC1992, YM+DMA (01, the TOS setting) or the DMA sound alone (00, 02, "
     "03), from this step on until the next one or Play; with Computer STE and the STE output chain, 3-channel modes",
     0, ymengine::kLmcMixMax, Form::Mix},
    {"SID depth",
     "SID Depth (sxx): the SID Voice's levels below 15 moved by -15 to +15, added to the SDP row of its table, from "
     "this step on until the next one or Play",
     0, ymengine::kSidDepthCmdMax, Form::Depth},
    {"Timer B detune",
     "Timer B Detune (dxx): the Timer B of a Sync Buzzer detuned by -100 to +100 cents, added to the instrument's "
     "own, from this step on until the next one or Play; with Timer B on",
     0, ymengine::kTimerBCmdMax, Form::Cents},
    {"Strum",
     "Strum (uxx): the chord voices of this step one after the other, 1 to 15 ticks apart, from the lowest Up or from "
     "the highest Down; the root keeps its time; 16 to 64 channels, polyphonic tracks",
     0, ymengine::kStrumCmdMax, Form::Strum},
    {"Step volume",
     "Step volume (vxx): Scaled (00) or Subtracted (01), for the notes of the track from this step on until the next "
     "one or the pattern's next pass, which starts with the track's own; at the same VOL, Subtracted ends a quiet "
     "note sooner; 3-channel modes, not the drum and DMA tracks",
     0, ymengine::kVolModeCmdMax, Form::VolMode},
}};

// Text of a value: a channel's letter, a gain in dB with its sign (0 flat), or the number.
std::string valueText(Form f, int v) {
    if (f == Form::Channel) return std::string(1, char('A' + v));
    if (f == Form::Db) {
        const int db = ymengine::steToneCmdDb(v);
        return db > 0 ? "+" + std::to_string(db) : std::to_string(db);
    }
    if (f == Form::Master) return std::to_string(ymengine::lmcMasterDb(v));
    if (f == Form::Side) return std::to_string(ymengine::lmcSideDb(v));
    if (f == Form::Mix) return v == ymengine::kLmcMixYm ? "YM+DMA" : "DMA " + std::to_string(v);
    if (f == Form::VolMode) return v == ymengine::kVolModeSubtracted ? "Subtracted" : "Scaled";
    if (f == Form::Strum) {
        const int d = v - ymengine::kStrumCmdCenter;
        return d > 0 ? "Up " + std::to_string(d) : d < 0 ? "Down " + std::to_string(-d) : "0";
    }
    if (f == Form::Depth || f == Form::Cents) {
        const int d = v - (f == Form::Depth ? ymengine::kSidDepthCmdCenter : ymengine::kTimerBCmdCenter);
        return d > 0 ? "+" + std::to_string(d) : std::to_string(d);
    }
    return std::to_string(v);
}

// A slide's xy: x up, y down; one speed of 15 at most in one direction (an older xy with both: their difference).
int slideSpeedOf(int xy) noexcept { return std::min(std::abs((xy >> 4) - (xy & 15)), 15); }
bool slideUp(int xy) noexcept { return (xy >> 4) >= (xy & 15); }
int slideXy(int speed, bool up) noexcept { return up ? speed << 4 : speed; }

// The curves of the Bxy and Nxy slides: those of the CRV row but Period, the notes'.
constexpr int kCurves = int(ymengine::SlideCurve::Period);
const char* const kCurveTip =
    "Curve (16 to 64 channels): Up, Down and the shapes of the CRV row but Period, from this step to the next command "
    "of its kind";

// Text of a slide's button: its direction, then the short name of its shape (CRV row) when it is not Linear.
std::string dirText(bool up, int curve) {
    std::string t = up ? "Up" : "Down";
    if (curve > 0) t += " " + std::string(ymseq::kSlideCurveShort[size_t(curve)]);
    return t;
}

// Typed number: digits only (the masks of the fields); nothing for an empty text. Capped at 100000 so that a long run
// of digits cannot overflow.
std::optional<int> number(const std::string& t) {
    if (t.empty()) return std::nullopt;
    int v = 0;
    for (const char c : t) {
        if (c < '0' || c > '9') return std::nullopt;
        v = std::min(v * 10 + (c - '0'), 100000);
    }
    return v;
}

}  // namespace

// Linear search: kOrder has 14 entries.
size_t CmdBox::row(SeqCmd k) noexcept {
    for (size_t i = 0; i < kOrder.size(); ++i)
        if (kOrder[i] == k) return i;
    return 0;
}

CmdBox& CmdBox::open(gemui::Desktop& d, Spec spec) {
    auto box = std::make_unique<CmdBox>(std::move(spec));
    box->layout(d);
    CmdBox& ref = *box;
    d.openModal(std::move(box));
    return ref;
}

// Builds one row per kind of kOrder (only the rows shown are added to the box): its check box, code, slider and value
// field, each field parsing what is typed in the form of its kind; a slide also gets its Up/Down (or Curve) button.
CmdBox::CmdBox(Spec spec) : spec_(std::move(spec)), entries_(spec_.entries) {
    title_ = "Commands - step " + std::to_string(spec_.step + 1);
    for (size_t i = 0; i < kOrder.size(); ++i) {
        const SeqCmd k = kOrder[i];
        const Kind& kind = kKinds[i];
        Row& r = rows_[i];
        r.check.setText(kind.label);
        r.check.setTip(kind.tip);
        r.check.onChange = [this, k](bool on) {
            entries_[slot(k)].on = on;
            show(k);
        };
        r.code.setRaw(true);  // a code, never translated
        r.code.setTip("The command as the Tracker writes it: its letter, then its value in hexadecimal");
        r.slider.setRange(kind.min, kind.max, 1);
        r.slider.setTip(kind.tip);
        r.slider.onChange = [this, k](double v) { change(k, int(v)); };
        if (spec_.shown[i])
            for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&r.check, &r.code, &r.slider, &r.field})
                add(*w);
        const int chars = kind.form == Form::Db || kind.form == Form::Master || kind.form == Form::Side ||
                                  kind.form == Form::Depth
                              ? 3
                          : kind.form == Form::Cents ? 4
                          : kind.form == Form::Strum ? 7
                          : kind.form == Form::Mix   ? 6
                          : kind.form == Form::VolMode ? 10
                                                     : int(std::to_string(kind.max).size());
        // Width of the value field in characters: the longest text of its form ("-80", "+100", "Down 15", "YM+DMA").
        r.field.setMinChars(chars);
        if (kind.form == Form::Channel || kind.form == Form::Db || kind.form == Form::Master ||
            kind.form == Form::Side || kind.form == Form::Mix || kind.form == Form::Depth || kind.form == Form::Cents ||
            kind.form == Form::Strum || kind.form == Form::VolMode)
            r.field.setWholeText(true);  // typed again
        else r.field.setMask(std::string(size_t(chars), '9'));
        // A typed value, read in the form of the kind; false (the text refused) when it is not one of its values.
        r.field.onCommit = [this, k, kind](const std::string& t) {
            if (kind.form == Form::Channel) {
                if (t.size() != 1) return false;
                const int c = (t[0] | 0x20) - 'a';
                if (c < kind.min || c > kind.max) return false;
                change(k, c);
                return true;
            }
            if (kind.form == Form::Db) {  // -12 to +12 dB, an odd value towards zero (lmc1992Step)
                const std::string digits = !t.empty() && (t[0] == '+' || t[0] == '-') ? t.substr(1) : t;
                const auto v = number(digits);
                if (!v || *v > 12) return false;
                change(k, ymengine::steToneCmdOf(!t.empty() && t[0] == '-' ? -*v : *v));
                return true;
            }
            if (kind.form == Form::Master || kind.form == Form::Side) {  // -80 (-40) to 0 dB, an odd value up
                const std::string digits = !t.empty() && (t[0] == '+' || t[0] == '-') ? t.substr(1) : t;
                const auto v = number(digits);
                const int low = kind.form == Form::Master ? 80 : 40;
                if (!v || *v > low || (!t.empty() && t[0] == '+' && *v != 0)) return false;
                change(k, (low - *v + 1) / 2);  // 2 dB per step of the byte: 0 is -80 (-40) dB
                return true;
            }
            if (kind.form == Form::VolMode) {  // Scaled or Subtracted, or 0 / 1
                std::string u;
                for (const char c : t)
                    if (c != ' ') u += char(c >= 'A' && c <= 'Z' ? c + 32 : c);
                if (u.empty()) return false;
                const int v = u == "0" || std::string("scaled").rfind(u, 0) == 0       ? ymengine::kVolModeScaled
                              : u == "1" || std::string("subtracted").rfind(u, 0) == 0 ? ymengine::kVolModeSubtracted
                                                                                      : -1;
                if (v < 0) return false;
                change(k, v);
                return true;
            }
            if (kind.form == Form::Strum) {  // Up n, Down n, +n, -n or 0
                std::string u;
                for (const char c : t)
                    if (c != ' ') u += char(c >= 'a' && c <= 'z' ? c - 32 : c);
                int sign = 1;
                if (u.rfind("UP", 0) == 0) u = u.substr(2);
                else if (u.rfind("DOWN", 0) == 0) {
                    u = u.substr(4);
                    sign = -1;
                } else if (!u.empty() && (u[0] == '+' || u[0] == '-')) {
                    sign = u[0] == '-' ? -1 : 1;
                    u = u.substr(1);
                }
                const auto v = number(u);
                if (!v || *v > ymengine::kStrumCmdCenter) return false;
                change(k, ymengine::kStrumCmdCenter + sign * *v);
                return true;
            }
            if (kind.form == Form::Depth || kind.form == Form::Cents) {  // a signed offset
                const std::string digits = !t.empty() && (t[0] == '+' || t[0] == '-') ? t.substr(1) : t;
                const auto v = number(digits);
                const int center = kind.form == Form::Depth ? ymengine::kSidDepthCmdCenter : ymengine::kTimerBCmdCenter;
                if (!v || *v > center) return false;
                change(k, center + (!t.empty() && t[0] == '-' ? -*v : *v));
                return true;
            }
            if (kind.form == Form::Mix) {  // YM+DMA, DMA, or the data typed
                std::string u;
                for (const char c : t)
                    if (c != ' ') u += char(c >= 'a' && c <= 'z' ? c - 32 : c);
                // "DMA 2" as shown reads back as 2 (the spaces are gone: "DMA2").
                if (u.size() > 3 && u.compare(0, 3, "DMA") == 0 && u[3] >= '0' && u[3] <= '9') u.erase(0, 3);
                if (u == "YM+DMA") change(k, ymengine::kLmcMixYm);
                else if (u == "DMA") change(k, 0);
                else if (const auto v = number(u); v && *v <= kind.max) change(k, *v);
                else return false;
                return true;
            }
            const auto v = number(t);
            if (!v) return false;
            if (kind.form == Form::Slide) changeSpeed(k, std::clamp(*v, kind.min, kind.max));
            else change(k, std::clamp(*v, kind.min, kind.max));
            return true;
        };
        if (kind.form == Form::Slide) {
            r.slider.onChange = [this, k](double v) { changeSpeed(k, int(v)); };
            r.up = slideUp(entries_[slot(k)].value);
            if (hasCurve(k)) {
                const Entry& c = entries_[slot(ymengine::seqSlideCurve(k))];
                r.curve = c.on ? std::clamp(c.value, 0, kCurves - 1) : 0;
            }
            r.dir.setTip(hasCurve(k) ? kCurveTip : "Direction of the slide: up or down");
            r.dir.setPopup(hasCurve(k));  // a menu of curves: the GEM shadow of a pop-up button
            r.dir.onClick = [this, k] {
                if (hasCurve(k)) return curveMenu(k);
                Row& rw = rows_[row(k)];
                rw.up = !rw.up;
                changeSpeed(k, slideSpeedOf(entries_[slot(k)].value));
            };
            if (spec_.shown[i]) add(r.dir);
        }
        // Values of an absent command: those of the box, in range.
        Entry& e = entries_[slot(k)];
        if (spec_.shown[i] && kind.form != Form::Slide) e.value = std::clamp(e.value, kind.min, kind.max);
    }
    cancel_.setTip("Close without changing the step");
    ok_.setTip("Write these commands into the step");
    ok_.setExit(true);  // closes the box: GEM's EXIT border
    cancel_.onClick = [this] { finish(kCancel); };
    ok_.onClick = [this] { finish(kOk); };
    add(cancel_);
    add(ok_);
    for (const SeqCmd k : kOrder) show(k);
}

CmdBox::~CmdBox() {
    // The controls are members: detach them before the widget goes.
    for (Row& r : rows_)
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&r.check, &r.code, &r.slider, &r.field, &r.dir})
            if (w->parent() == this) remove(*w);
    for (gemui::Button* b : {&cancel_, &ok_}) remove(*b);
}

void CmdBox::show(SeqCmd k) {
    const Entry& e = entries_[slot(k)];
    const Kind& kind = kKinds[row(k)];
    Row& r = rows_[row(k)];
    r.check.setChecked(e.on);
    // A command the target format cannot export: its check box greyed out once off, its reason as the
    // tooltip.
    const std::string& why = spec_.off[row(k)];
    const bool off = !why.empty() && !e.on;
    r.check.setEnabled(!off);
    if (!why.empty()) r.check.setTip(off ? why : kKinds[row(k)].tip);
    // Unchecked, the slider, the value and the slide's button are greyed (Indus, 12/11/2026 19:30).
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&r.slider, &r.field, &r.dir}) w->setEnabled(e.on);
    r.field.setDim(!e.on);  // a value field takes no input while dim (.val.dis): not typed into while unchecked
    char code[8];
    std::snprintf(code, sizeof code, "%c%02X", ymengine::kSeqCmdLetters[size_t(k)], e.value & 0xff);
    r.code.setText(code);
    r.code.setDim(!e.on);
    const int v = kind.form == Form::Slide ? slideSpeedOf(e.value) : e.value;
    r.slider.setValue(v);
    r.field.setText(valueText(kind.form, v));
    if (kind.form == Form::Slide) r.dir.setText(dirText(r.up, r.curve));
}

// Any change of a value checks its row: a value chosen puts the command into the step.
void CmdBox::change(SeqCmd k, int value) {
    Entry& e = entries_[slot(k)];
    e.value = value;
    e.on = true;  // a value chosen: the command goes into the step
    show(k);
}

// A slide's speed written as xy in the row's direction.
void CmdBox::changeSpeed(SeqCmd k, int speed) { change(k, slideXy(speed, rows_[row(k)].up)); }

void CmdBox::curveMenu(SeqCmd k) {
    gemui::Desktop* d = desktop();
    if (!d) return;
    const Row& r = rows_[row(k)];
    // A choice keeps the speed and turns the slide on, as the Up/Down button does.
    const auto choose = [this, k](bool up, int curve) {
        Row& rw = rows_[row(k)];
        rw.up = up;
        rw.curve = curve;
        changeSpeed(k, slideSpeedOf(entries_[slot(k)].value));
    };
    std::vector<gemui::MenuItem> items;
    for (const bool up : {true, false}) {
        gemui::MenuItem m;
        m.label = up ? "Up" : "Down";
        m.pick = [this, k, up, choose] { choose(up, rows_[row(k)].curve); };
        items.push_back(std::move(m));
    }
    items.push_back(gemui::MenuItem::separatorItem());
    gemui::MenuItem shapes;
    shapes.label = "Curve";
    shapes.subMarks = true;
    shapes.subCur = r.curve;
    for (int i = 0; i < kCurves; ++i) {
        if (std::find(ymseq::kSlideCurveSeps.begin(), ymseq::kSlideCurveSeps.end(), i) != ymseq::kSlideCurveSeps.end())
            shapes.sub.push_back(gemui::MenuItem::separatorItem());
        gemui::MenuItem m;
        m.label = std::string(ymseq::kSlideCurveNames[size_t(i)]);
        m.pick = [this, k, i, choose] { choose(rows_[row(k)].up, i); };
        shapes.sub.push_back(std::move(m));
    }
    items.push_back(std::move(shapes));
    gemui::MenuList::open(*d, std::move(items), r.up ? 0 : 1, r.dir.box(), false, false, r.dir.popup());
}

void CmdBox::layout(const gemui::Desktop& d) {
    const double lh = Font::lineBox("0", 16).height();
    double labelW = 0, fieldW = 0, codeW = 0;
    size_t rows = 0;
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (!spec_.shown[i]) continue;
        labelW = std::max(labelW, std::ceil(rows_[i].check.naturalWidth()));
        codeW = std::max(codeW, std::ceil(rows_[i].code.naturalWidth()));
        fieldW = std::max(fieldW, rows_[i].field.naturalWidth());
        ++rows;
    }
    double dirW = 0;  // the widest text the button can show
    for (const bool up : {true, false})
        for (int c = 0; c < (spec_.curves ? kCurves : 1); ++c)
            dirW = std::max(dirW, std::ceil(gemui::Button(dirText(up, c)).naturalWidth()));
    const int optionH = rows_[0].dir.naturalHeight();
    const double rowH = std::max(lh, double(optionH));
    const double rowsW = labelW + kColGap + codeW + kColGap + kSliderW + kColGap + fieldW + kColGap + dirW;
    const double buttonsW = std::ceil(cancel_.naturalWidth()) + kButtonSpacing + std::ceil(ok_.naturalWidth());
    const double content = std::ceil(std::max({rowsW, buttonsW, Font::width(title_, 16)}));
    const int buttonH = cancel_.naturalHeight();
    const double rowsH = double(rows) * rowH + double(rows - 1) * kRowGap;
    // Box: the alert's 2 px frame on each side, its paddings, the title line, then the rows and the buttons.
    const double w = content + 2 * kPadX + 4;
    const double h = 2 + kPadY + gemui::Alert::kLineHeight + kParagraphGap + rowsH + kButtonsGap + buttonH + kPadY + 2;
    const double x = std::floor(d.width() / 2.0 - w / 2), y = std::floor(d.height() * 0.38 - h / 2);
    setBox({x, y, w, h});
    titleTop_ = y + 2 + kPadY;
    const double x0 = x + 2 + kPadX + std::floor((content - rowsW) / 2);
    double ry = titleTop_ + gemui::Alert::kLineHeight + kParagraphGap;
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (!spec_.shown[i]) continue;
        Row& r = rows_[i];
        r.check.setBox({x0, ry + (rowH - lh) / 2, labelW, lh});
        r.code.setBox({x0 + labelW + kColGap, ry + (rowH - lh) / 2, codeW, lh});
        const double sx = x0 + labelW + kColGap + codeW + kColGap, sy = ry + (rowH - 16) / 2;
        r.slider.setBox({sx, sy, double(kSliderW), 16});
        const double fx = sx + kSliderW + kColGap;
        r.field.setBox({fx + fieldW - r.field.naturalWidth(), ry + (rowH - lh) / 2, r.field.naturalWidth(), lh});
        const double dx = fx + fieldW + kColGap;  // the slides' Up/Down or Curve
        r.dir.setBox({dx, ry + (rowH - optionH) / 2, dirW, double(optionH)});
        ry += rowH + kRowGap;
    }
    double bx = x + 2 + kPadX + std::floor((content - buttonsW) / 2);
    const double by = ry - kRowGap + kButtonsGap;
    for (gemui::Button* b : {&cancel_, &ok_}) {
        const double bw = std::ceil(b->naturalWidth());
        b->setBox({bx, by, bw, double(buttonH)});
        bx += bw + kButtonSpacing;
    }
}

// The frame of the box, then its title centred on the alert's first line.
void CmdBox::paint(gemui::Painter& p) {
    WindowFrame::paint(p);
    const gemui::Box& b = box();
    const double contentX = b.x + 2 + kPadX, contentW = b.w - 4 - 2 * kPadX;
    const int baseline = gemui::snap(titleTop_ + (gemui::Alert::kLineHeight - 16) / 2 + Font::ascent(16));
    p.textAt(title_, contentX + (contentW - Font::width(title_, 16)) / 2, baseline, 16, gemui::colors::kBlack);
}

bool CmdBox::keyDown(const gemui::KeyEvent& e) {
    // Enter and Escape: Cancel, the default button (tenth DAW test, item 121).
    if (e.key == gemui::Key::Enter || e.key == gemui::Key::Escape) finish(kCancel);
    return true;  // a modal box keeps the keyboard
}

void CmdBox::finish(int button) {
    // The curves of the slides shown: with their slide, a shape other than Linear.
    for (size_t i = 0; i < kOrder.size(); ++i) {
        const SeqCmd k = kOrder[i];
        if (!spec_.shown[i] || !hasCurve(k)) continue;
        Entry& c = entries_[slot(ymengine::seqSlideCurve(k))];
        c.value = rows_[i].curve;
        c.on = entries_[slot(k)].on && c.value > 0;
    }
    // Copied first: closeModal destroys this box, with spec_ and entries_.
    const auto ok = spec_.ok;
    const Entries entries = entries_;
    if (gemui::Desktop* d = desktop()) d->closeModal(*this);  // destroys the box
    if (button == kOk && ok) ok(entries);
}

}  // namespace stym::pluginui
