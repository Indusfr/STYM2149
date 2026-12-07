// STYM2149 — pluginui: Piano Roll boxes (step volume, gate, pan, track length, Euclidean generator)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// .gemmenu boxes of the prototype (openVolMenu, gatPopup, panPopup, plenBtn.onclick, euclidBtn.onclick): white
// background, 2 px border, closed by a press outside them or by Escape. They live in the menu layer of the desktop.
// The desktop owns an open box and destroys it when it closes: a box keeps no pointer that outlives it, and whatever
// points to a box must forget it on destruction (EuclidBox).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>

#include "gemui/Alert.h"
#include "gemui/Desktop.h"
#include "gemui/Look.h"
#include "plugincore/Mapping.h"
#include "pluginui/IconData.h"
#include "pluginui/MainWindow.h"
#include "pluginui/SeqWindow.h"
#include "ymseq/Euclid.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Box;
using gemui::Button;
using gemui::Font;
using gemui::Painter;
using gemui::Rect;
using gemui::Slider;
namespace colors = gemui::colors;

namespace {

// JavaScript parseInt: integer at the start of the text (spaces and sign allowed), nothing otherwise.
std::optional<int> parseIntJs(const std::string& t) {
    const char* s = t.c_str();
    while (*s == ' ' || *s == '\t') ++s;
    char* end = nullptr;
    const long v = std::strtol(s, &end, 10);
    if (end == s) return std::nullopt;
    return int(std::clamp<long>(v, -1000000, 1000000));
}

double lineH(int px) { return Font::lineBox("0", px).height(); }

// .gemmenu: white box with a 2 px border; it keeps the presses made on its background.
class PopupBox : public gemui::Widget {
public:
    void paint(Painter& p) override {
        p.fill(bounds(), colors::kWhite);
        p.frame(bounds(), 2, colors::kBlack);
    }
    bool acceptsMouse() const noexcept override { return true; }

protected:
    void close() {
        if (gemui::Desktop* d = desktop()) d->closePopup(*this);
    }
};

// One-line text (bold of the prototype: second pass offset by one pixel).
class Text : public gemui::Widget {
public:
    Text(std::string t, int px, gemui::Color c = colors::kBlack, bool bold = false)
        : text_(std::move(t)), px_(px), color_(c), bold_(bold) {}
    void setText(std::string t) {
        text_ = std::move(t);
        repaint();
    }
    double naturalWidth() const { return Font::width(text_, px_) + (bold_ ? 1 : 0); }
    void setCenter(bool c) { center_ = c; }
    void paint(Painter& p) override {
        const Box& b = box();
        const double x = center_ ? b.x + (b.w - Font::width(text_, px_)) / 2 : b.x;
        const double top = b.y + (b.h - lineH(px_)) / 2;
        p.text(text_, x, top, px_, color_);
        if (bold_) p.text(text_, x + 1, top, px_, color_);
    }

private:
    std::string text_;
    int px_;
    gemui::Color color_;
    bool bold_;
    bool center_ = false;
};

// Box with a slider, a field and two buttons (gatPopup, panPopup, Track length).
class ValuePopup : public PopupBox {
public:
    struct Spec {
        std::string title, titleTip;
        int min = 0, max = 100, value = 0;
        std::string text;
        int textW = 36;
        std::string suffix;
        std::string rangeTip, textTip;
        std::string chanLabel, chanTip, setTip;
        int fallback = 0;  // value of the slider when the field cannot be read
        // Decimals of the value (an automation point's): the slider runs in 10^-decimals steps (min, max,
        // value and fallback given in those steps), the field shows and reads the value itself.
        int decimals = 0;
        // Right button (Set, with the text entered) or left button (Channel, Center, Global: chan = true).
        std::function<void(bool chan, const std::string& text)> apply;
        // A toggle on the left of the buttons' row, acting at once (Fade of the Note cut box); none if empty.
        std::string toggle, toggleTip;
        bool toggleOn = false, toggleEnabled = true;
        std::function<void(bool on)> onToggle;
        // A value after the toggle, acting at once and greyed while the toggle is off (length of the Fade);
        // none if its mask is empty.
        std::string toggleMask, toggleValueTip;
        int toggleMin = 0, toggleMax = 0, toggleValue = 0;
        std::function<void(int v)> onToggleValue;
    };

    ValuePopup(Spec spec, const Rect& anchor, int deskW) : spec_(std::move(spec)), title_(spec_.title, 16) {
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&title_, &range_, &field_, &chan_, &set_})
            add(*w);
        if (!spec_.suffix.empty()) add(suffix_);
        const bool toggle = !spec_.toggle.empty();
        if (toggle) {
            add(toggle_);
            toggle_.setText(spec_.toggle);
            toggle_.setOn(spec_.toggleOn);
            toggle_.setEnabled(spec_.toggleEnabled);
            toggle_.setTip(spec_.toggleTip);
            toggle_.onClick = [this] {
                toggle_.setOn(!toggle_.on());
                tvalue_.setDim(!toggle_.on());
                if (spec_.onToggle) spec_.onToggle(toggle_.on());
            };
        }
        const bool tvalue = toggle && !spec_.toggleMask.empty();
        if (tvalue) {
            add(tvalue_);
            tvalue_.setMinChars(int(spec_.toggleMask.size()));
            tvalue_.setMask(spec_.toggleMask);
            tvalue_.setText(std::to_string(spec_.toggleValue) + unitOf(spec_.toggleMask));
            tvalue_.setTip(spec_.toggleValueTip);
            tvalue_.setDim(!spec_.toggleEnabled || !spec_.toggleOn);
            tvalue_.onCommit = [this](const std::string& t) {
                const auto v = gemui::typedNumber(t);
                if (!v) return false;
                const int n = std::clamp(int(std::lround(*v)), spec_.toggleMin, spec_.toggleMax);
                tvalue_.setText(std::to_string(n) + unitOf(spec_.toggleMask));
                if (spec_.onToggleValue) spec_.onToggleValue(n);
                return true;
            };
        }
        title_.setTip(spec_.titleTip);
        range_.setRange(spec_.min, spec_.max, 1);
        range_.setValue(spec_.value);
        range_.setTip(spec_.rangeTip);
        field_.setText(spec_.text);
        field_.setTip(spec_.textTip);
        chan_.setText(spec_.chanLabel);
        chan_.setTip(spec_.chanTip);
        set_.setText("Set");
        set_.setTip(spec_.setTip);
        range_.onChange = [this](double v) { field_.setText(shown(int(v))); };
        field_.onChange = [this] {
            if (spec_.decimals > 0) {
                const auto v = gemui::typedNumber(field_.text());
                range_.setValue(std::clamp(v ? int(std::lround(*v * scale())) : spec_.fallback, spec_.min, spec_.max));
                return;
            }
            const auto v = parseIntJs(field_.text());
            range_.setValue(std::clamp(v && *v ? *v : spec_.fallback, spec_.min, spec_.max));
        };
        field_.onEnter = [this] { set_.onClick(); };
        chan_.onClick = [this] { finish(true); };
        set_.onClick = [this] { finish(false); };

        // Layout: padding 8, title (margin 6), 150 px slider, space, field [, suffix], buttons on the right (margin 8).
        // Width: content, padding (2 × 8) and border (2 × 2); the box opens under the cell, its left edge kept
        // between 4 px and 220 px from the desktop's sides.
        const double lh = lineH(16), sp = Font::advance(' ', 16);
        const double sufW = spec_.suffix.empty() ? 0 : Font::width(spec_.suffix, 16);
        const double rowW = 150 + sp + spec_.textW + sufW;
        const double bw = chan_.naturalWidth() + sp + set_.naturalWidth();
        const double vw = tvalue ? tvalue_.naturalWidth() + sp : 0;
        const double tw = toggle ? toggle_.naturalWidth() + vw + 2 * sp : 0;
        const double content = std::max({rowW, title_.naturalWidth(), tw + bw});
        const double w = content + 16 + 4;
        const double x = std::max(4.0, std::min(double(anchor.x), double(deskW - 220)));
        const double y = anchor.bottom() + 2;
        const double x0 = x + 10;
        double y0 = y + 10;
        title_.setBox({x0, y0, title_.naturalWidth(), lh});
        y0 += lh + 6;
        const double rowH = std::max(lh, 16.0);
        range_.setBox({x0, y0 + (rowH - 16) / 2, 150, 16});
        field_.setBox({x0 + 150 + sp, y0 + (rowH - lh) / 2, double(spec_.textW), lh});
        if (!spec_.suffix.empty()) {
            suffix_.setText(spec_.suffix);
            suffix_.setBox({x0 + 150 + sp + spec_.textW, y0 + (rowH - lh) / 2, sufW, lh});
        }
        y0 += rowH + 8;
        const double bh = set_.naturalHeight();
        set_.setBox({x0 + content - set_.naturalWidth(), y0, set_.naturalWidth(), bh});
        chan_.setBox({x0 + content - bw, y0, chan_.naturalWidth(), bh});
        if (toggle) toggle_.setBox({x0, y0, toggle_.naturalWidth(), bh});
        if (tvalue)
            tvalue_.setBox({x0 + toggle_.naturalWidth() + sp, y0 + (bh - lh) / 2, tvalue_.naturalWidth(), lh});
        y0 += bh;
        setBox({x, y, w, y0 + 10 - y});
    }

private:
    void finish(bool chan) {
        // The box closes (and is destroyed) before the action.
        const auto apply = spec_.apply;
        const std::string text = field_.text();
        close();
        if (apply) apply(chan, text);
    }

    double scale() const noexcept { return std::pow(10.0, spec_.decimals); }
    std::string shown(int v) const {
        if (spec_.decimals <= 0) return std::to_string(v);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.*f", spec_.decimals, double(v) / scale());
        return buf;
    }

    // The unit after the digits of a mask ("999 ms": " ms").
    static std::string unitOf(const std::string& mask) {
        const size_t e = mask.find_last_of("9.");
        return e == std::string::npos ? std::string() : mask.substr(e + 1);
    }

    Spec spec_;
    Text title_;
    Slider range_;
    gemui::TextField field_;
    Text suffix_{"", 16};
    Button chan_, set_, toggle_;
    gemui::ValueField tvalue_;
};

// Slider that a right click sets back (sixth DAW test, item 75).
class ResetSlider : public Slider {
public:
    std::function<void()> onReset;
    void mouseDown(const gemui::MouseEvent& e) override {
        if (e.button == gemui::MouseButton::Right) {
            if (onReset) onReset();
            return;
        }
        Slider::mouseDown(e);
    }
};

// #volmenu: vertical slider (96 px), value below; each move is heard at once. The value can be typed: two
// positions, or the signed values without a mask. A toggle can follow the value (Slide of the VOL row).
class VolPopup : public PopupBox {
public:
    VolPopup(SliderPopupSpec spec, const Rect& anchor, int deskW, int deskH)
        : set_(std::move(spec.set)), onToggle_(std::move(spec.onToggle)), onTyped_(std::move(spec.onTyped)),
          onReset_(std::move(spec.onReset)) {
        add(range_);
        add(value_);
        const bool toggle = !spec.toggle.empty();
        if (toggle) {
            add(toggle_);
            toggle_.setText(spec.toggle);
            toggle_.setOn(spec.toggleOn);
            toggle_.setEnabled(spec.toggleEnabled);
            toggle_.setTip(spec.toggleTip);
            toggle_.onClick = [this] {
                toggle_.setOn(!toggle_.on());
                if (onToggle_) onToggle_(toggle_.on());
            };
        }
        range_.setVertical(true);
        range_.setRange(spec.min, spec.max, 1);
        range_.setValue(spec.value);
        range_.setTip("Drag to set the value, right click to set it back");
        const int chars = int(std::max(std::to_string(spec.min).size(), std::to_string(spec.max).size()));
        value_.setMinChars(chars);
        if (spec.min >= 0) value_.setMask(std::string(size_t(chars), '9'));
        value_.setText(std::to_string(spec.value));
        range_.onChange = [this](double v) {
            if (!value_.editing()) value_.setText(std::to_string(int(v)));
            if (set_) set_(int(v));
        };
        range_.onReset = [this, reset = spec.reset] {
            range_.input(reset);
            if (onReset_) onReset_();
        };
        value_.onCommit = [this](const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (!v) return false;
            range_.input(*v);
            value_.setText(std::to_string(int(range_.value())));
            // Typed from the window under it: Enter, which the field takes, also closes the box.
            if (typed_) finish();
            return true;
        };
        // Size: column as wide as the value (20 px at least) or the toggle, padding 4 and border 2 on each side;
        // height: border, padding, 96 px slider, 2 px, value line [, 4 px, toggle], padding, border. Under the cell, or
        // above it at the bottom of the desktop.
        const double lh = lineH(16);
        const double tw = toggle ? std::ceil(toggle_.naturalWidth()) : 0;
        const double th = toggle ? 4.0 + toggle_.naturalHeight() : 0;
        const double cw = std::max({20.0, value_.naturalWidth(), tw});
        const double mw = cw + 8 + 4, mh = 2 + 6 + 96 + 2 + lh + th + 6 + 2;
        double x = anchor.x, y = anchor.bottom() + 2;
        if (x + mw > deskW - 4) x = deskW - mw - 4;
        if (y + mh > deskH - 4) y = anchor.y - mh - 2;
        setBox({x, y, mw, mh});
        const double wrapX = x + 2 + 4 + (cw - 20) / 2;
        range_.setBox({wrapX + 2, y + 8, 16, 96});  // 96 px rotated inside a 20 px .trwrap
        const double vw = std::max(20.0, value_.naturalWidth());
        value_.setBox({x + 6 + std::floor((cw - vw) / 2), y + 8 + 96 + 2, vw, lh});
        if (toggle) toggle_.setBox({x + 6, y + 8 + 96 + 2 + lh + 4, cw, double(toggle_.naturalHeight())});
    }

    // A key from the window that opened the box. The first digit starts an empty input, as the value field
    // of the Tracker's VOL column takes one; Enter sets what was typed, closes the box, then onTyped runs.
    bool typeKey(const gemui::KeyEvent& e) {
        if (!onTyped_) return false;
        const bool digit = e.key == gemui::Key::Character && e.ch >= U'0' && e.ch <= U'9';
        if (!value_.editing()) {
            if (e.key == gemui::Key::Enter) {
                finish();
                return true;
            }
            if (!digit) return false;
            value_.setText("");
            value_.beginEdit();
            typed_ = true;
        }
        if (e.key == gemui::Key::Enter) {
            value_.endEdit(true);  // sets the value and closes the box
            return true;
        }
        if (!digit && e.key != gemui::Key::Backspace) return false;
        return value_.keyDown(e);
    }

private:
    // The box closes (and is destroyed) before the action.
    void finish() {
        const auto done = onTyped_;
        close();
        done();
    }

    std::function<void(int)> set_;
    std::function<void(bool)> onToggle_;
    std::function<void()> onTyped_;
    std::function<void()> onReset_;
    bool typed_ = false;  // the input was started by typeKey
    ResetSlider range_;
    gemui::ValueField value_;
    Button toggle_;
};

// Previews of the Euclidean layers. A layer: its figure, whether it plays (an off layer is drawn in grey
// while it is the one edited) and whether it is the one edited.
struct EuclidShown {
    ymseq::EuclidFigure fig;
    bool on = true, edited = false;
    int layer = 0;  // 0 to 3: its colour
};

// Ink of a layer (Indus, 18/11/2026 08:00): in Color, each layer its own (blue, red, green, magenta, as the
// ST's low resolution), paler when it does not play; in Mono, black, dark grey when it does not play. A hit that is
// not an accent: the ink mixed with white.
gemui::Color euclidInk(int layer, bool on) noexcept {
    static constexpr gemui::Color kInks[] = {gemui::rgb(0x00, 0x00, 0xAA), gemui::rgb(0xCC, 0x00, 0x00),
                                             gemui::rgb(0x00, 0x88, 0x00), gemui::rgb(0xAA, 0x00, 0xAA)};
    if (!gemui::falconLook()) return on ? colors::kBlack : gemui::rgb(0x55, 0x55, 0x55);
    const gemui::Color c = kInks[size_t(std::clamp(layer, 0, 3))];
    return on ? c : gemui::mix(c, colors::kWhite, 0.6);
}
gemui::Color euclidHit(int layer, bool on) noexcept {
    if (!gemui::falconLook()) return on ? gemui::rgb(0x7A, 0x7A, 0x7A) : colors::kGrey;
    return gemui::mix(euclidInk(layer, on), colors::kWhite, 0.45);
}

// Monochrome (Indus, 02/12/2026, choice A): layer 1 solid, the others each in their own weave and dashes.
// The weave of a hit that is not an accent (layer 2 a 50 % checkerboard, 3 sparse dots, 4 diagonals) and the dashes
// of the polygon's lines (2 dotted, 3 dashes, 4 dash-dot), in pixels on and off; layer 1 keeps its solid grey and line.
bool euclidWeave(Painter& p, const Rect& r, int layer, gemui::Color ink) {
    if (gemui::falconLook() || layer <= 0) return false;
    gemui::Tile t;
    if (layer == 1) {
        t.w = t.h = 2;
        t.px = {ink, colors::kWhite, colors::kWhite, ink};
    } else if (layer == 2) {
        t.w = 4;
        t.h = 2;
        t.px.fill(colors::kWhite);
        t.px[0] = t.px[6] = ink;
    } else {
        t.w = t.h = 4;
        t.px.fill(colors::kWhite);
        for (int i = 0; i < 4; ++i) t.px[size_t(i * 4 + (3 - i))] = ink;
    }
    p.tile(r, t, {r.x, r.y});
    return true;
}
void euclidLine(Painter& p, gemui::Point a, gemui::Point b, gemui::Color ink, int thick, int layer, int& phase) {
    static constexpr std::array<std::array<int, 4>, 4> kDashes = {
        {{1, 0, 0, 0}, {1, 1, 0, 0}, {4, 2, 0, 0}, {4, 2, 1, 2}}};
    if (gemui::falconLook() || layer <= 0) {
        p.line(a, b, ink, thick);
        return;
    }
    const auto& d = kDashes[size_t(std::clamp(layer, 0, 3))];
    // A thick line (the layer edited) its dashes as much longer, so that its squares do not fill the gaps.
    const int period = (d[0] + d[1] + d[2] + d[3]) * thick;
    const int n = std::max(std::abs(b.x - a.x), std::abs(b.y - a.y));
    for (int i = 0; i <= n; ++i, ++phase) {
        int k = phase % period, seg = 0;
        while (k >= d[size_t(seg)] * thick) k -= d[size_t(seg++)] * thick;
        if (seg % 2 != 0) continue;  // a gap
        const double f = n ? double(i) / n : 0;
        const int x = int(std::lround(a.x + (b.x - a.x) * f)), y = int(std::lround(a.y + (b.y - a.y) * f));
        p.fill({x, y, thick, thick}, ink);
    }
}

// The rows: one per layer shown, the cells sharing the width (black accent, grey hit, white rest), the edited layer
// marked at the left; under the cells, the step Listen plays.
class EuclidPreview : public gemui::Widget {
public:
    static constexpr int kRowH = 12, kGap = 4;
    static double heightFor(int rows) { return rows * kRowH + (rows - 1) * kGap + 2; }
    void set(std::vector<EuclidShown> layers) {
        layers_ = std::move(layers);
        repaint();
    }
    void setPlay(int step) {
        if (play_ == step) return;
        play_ = step;
        repaint();
    }
    int play() const noexcept { return play_; }
    const std::vector<EuclidShown>& layers() const noexcept { return layers_; }
    void paint(Painter& p) override {
        const Rect r = bounds();
        int y = r.y;
        for (const EuclidShown& l : layers_) {
            const ymseq::EuclidFigure& f = l.fig;
            const int S = std::max(1, f.steps);
            const int pitch = std::max(3, (r.w - 6) / S);
            const int t = pitch >= 12 ? 2 : 1, cw = pitch >= 12 ? pitch - 2 : pitch - 1;
            const gemui::Color ink = euclidInk(l.layer, l.on);
            if (l.edited) p.fill({r.x, y, 3, kRowH}, ink);
            int x = r.x + 6;
            for (int i = 0; i < S; ++i, x += pitch) {
                const bool on = i < int(f.hits.size()) && f.hits[size_t(i)];
                const bool hi = i < int(f.accents.size()) && f.accents[size_t(i)];
                if (!(on && !hi && euclidWeave(p, {x, y, cw, kRowH}, l.layer, ink)))
                    p.fill({x, y, cw, kRowH}, hi ? ink : on ? euclidHit(l.layer, l.on) : colors::kWhite);
                p.frame({x, y, cw, kRowH}, t, ink);
                if (play_ >= 0 && i == play_ % S) p.fill({x, y + kRowH + 1, cw, 2}, colors::kBlack);
            }
            y += kRowH + kGap;
        }
    }

private:
    std::vector<EuclidShown> layers_;
    int play_ = -1;
};

// The circle (point 1): one ring per layer shown, the outer one first; the steps clockwise from the top, a hit
// as a square (black on an accent), joined to the next hit; the step Listen plays framed.
class EuclidCircle : public gemui::Widget {
public:
    void set(std::vector<EuclidShown> layers) {
        layers_ = std::move(layers);
        repaint();
    }
    void setPlay(int step) {
        if (play_ == step) return;
        play_ = step;
        repaint();
    }
    void paint(Painter& p) override {
        const Rect r = bounds();
        const double cx = r.x + r.w / 2.0, cy = r.y + r.h / 2.0;
        const double R0 = std::min(r.w, r.h) / 2.0 - 5;
        const double ring = layers_.size() > 1 ? std::min(14.0, (R0 - 10) / double(layers_.size() - 1)) : 0;
        for (size_t li = 0; li < layers_.size(); ++li) {
            const EuclidShown& l = layers_[li];
            const ymseq::EuclidFigure& f = l.fig;
            const int S = std::max(1, f.steps);
            const double R = R0 - double(li) * ring;
            const gemui::Color ink = euclidInk(l.layer, l.on);
            auto at = [&](int i) {
                const double a = 2 * 3.14159265358979 * i / S;
                return gemui::Point{int(std::lround(cx + R * std::sin(a))), int(std::lround(cy - R * std::cos(a)))};
            };
            std::vector<int> hits;
            for (int i = 0; i < S; ++i)
                if (i < int(f.hits.size()) && f.hits[size_t(i)]) hits.push_back(i);
            int phase = 0;  // the dashes run on from one side to the next
            if (hits.size() >= 2)
                for (size_t h = 0; h < hits.size(); ++h)
                    euclidLine(p, at(hits[h]), at(hits[(h + 1) % hits.size()]), ink,
                               l.edited && layers_.size() > 1 ? 2 : 1, l.layer, phase);
            for (int i = 0; i < S; ++i) {
                const gemui::Point c = at(i);
                const bool on = i < int(f.hits.size()) && f.hits[size_t(i)];
                const bool hi = i < int(f.accents.size()) && f.accents[size_t(i)];
                if (on) {
                    p.fill({c.x - 3, c.y - 3, 7, 7}, hi ? ink : gemui::falconLook() ? euclidHit(l.layer, l.on) : colors::kWhite);
                    p.frame({c.x - 3, c.y - 3, 7, 7}, 1, ink);
                } else {
                    p.fill({c.x - 1, c.y - 1, 2, 2}, ink);
                }
                if (play_ >= 0 && i == play_ % S) p.frame({c.x - 5, c.y - 5, 11, 11}, 1, colors::kBlack);
            }
        }
    }

private:
    std::vector<EuclidShown> layers_;
    int play_ = -1;
};

}  // namespace

// Factories of the slider boxes (declared in Widgets.h): the box is handed to Desktop::openPopup, which owns it.
bool sliderPopupKey(gemui::Widget& popup, const gemui::KeyEvent& e) {
    auto* box = dynamic_cast<VolPopup*>(&popup);
    return box && box->typeKey(e);
}

std::unique_ptr<gemui::Widget> makeSliderPopup(SliderPopupSpec spec, const Rect& anchor, int deskW, int deskH) {
    return std::make_unique<VolPopup>(std::move(spec), anchor, deskW, deskH);
}

// VOL box: 0-15, nothing else.
std::unique_ptr<gemui::Widget> makeVolumePopup(int value, std::function<void(int)> set, const Rect& anchor, int deskW,
                                               int deskH) {
    SliderPopupSpec spec;
    spec.value = value;
    spec.set = std::move(set);
    return makeSliderPopup(std::move(spec), anchor, deskW, deskH);
}

// ------------------------------------------------------------------------------------------- volume, gate, pan

void SeqWindow::openVol(const Rect& cell, int s, std::function<void()> onTyped) {
    // openVolMenu: the value applies live (the undo step armed by the press is taken at the first change).
    desk().closePopups();
    SliderPopupSpec spec;
    // a held step shows the level in force; a value set there holds from that step on, and the right click
    // that sets the slider back leaves the step with nothing set again.
    spec.value = ymengine::seqVolAt(lane(), s);
    if (ymengine::seqHeldAt(lane(), s)) spec.reset = s > 0 ? ymengine::seqVolAt(lane(), s - 1) : 15;  // what it shows then
    spec.set = [this, s, at = stepTarget()](int nv) {
        if (!stillOn(at)) return;
        editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            ymengine::seqSetVol(l, s, nv);
            return true;
        });
    };
    spec.onReset = [this, s, at = stepTarget()] {
        if (!stillOn(at)) return;
        editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.vol[size_t(s)] = 15;
            return true;
        });
    };
    // Slide: the volume of the step glides to that of the next step (Gxx); not on the drums.
    spec.toggle = "Slide";
    spec.toggleOn = lane().cmdAt(ymengine::SeqCmd::VolGlide, s) != 0;
    spec.toggleEnabled = !drum();
    spec.toggleTip = drum() ? "Slide: not on a drum track"
                            : "Slide: the volume of this step glides to that of the next step";
    spec.onToggle = [this, s, at = stepTarget()](bool on) {
        if (!stillOn(at)) return;
        editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            if (on) l.setCmd(s, ymengine::seqCmd(ymengine::SeqCmd::VolGlide, 1));
            else l.clearCmd(ymengine::SeqCmd::VolGlide, s);
            return true;
        });
    };
    spec.onTyped = std::move(onTyped);
    desk().openPopup(makeSliderPopup(std::move(spec), cell, desk().width(), desk().height()));
}

// The settings window of what a GEN, SRC, ENV, FX or SND cell holds (StepSoundWindow, or TRACK FX / MASTER FX for one
// step); false for an empty cell, which the right button then erases.
bool SeqWindow::openStepSound(SeqLane row, int s) {
    const ymseq::Lane& l = lane();
    const size_t k = size_t(s);
    using Kind = StepSoundWindow::Kind;
    switch (row) {
    case SeqLane::Fx: {
        if (!l.fx[k]) return false;
        desk().closePopups();
        const int fx = std::min<int>(l.fx[k], ymengine::kSeqFxMax);
        m_.stepWin_.openFor(Kind::Generator, s, ymengine::kSeqFxGen[size_t(fx)]);
        return true;
    }
    case SeqLane::Mix:
        if (!l.mix[k]) return false;
        desk().closePopups();
        m_.stepWin_.openFor(Kind::Source, s, l.mix[k]);
        return true;
    case SeqLane::Env:
        if (!l.cmdAt(ymengine::SeqCmd::Shape, s) && !l.cmdAt(ymengine::SeqCmd::Retrig, s)) return false;
        desk().closePopups();
        m_.stepWin_.openFor(Kind::Envelope, s, 0);
        return true;
    case SeqLane::Insert:  // FX and SND: TRACK FX and MASTER FX for this cell
    case SeqLane::Send: {
        const bool master = row == SeqLane::Send;
        if (!l.cmdAt(master ? ymengine::SeqCmd::Send : ymengine::SeqCmd::Insert, s)) return false;
        desk().closePopups();
        (master ? m_.stepMasterFx_ : m_.stepTrackFx_).openStep(proj().current, cur(), s);
        return true;
    }
    default: return false;
    }
}

// gatPopup: gate of step s in % (0 = the channel's gate, also Channel); the change takes the undo step armed by the
// press on the GAT cell.
void SeqWindow::openGate(const Rect& cell, int s) {
    desk().closePopups();
    auto apply = [this, s, at = stepTarget()](bool chan, int typed) {
        if (!stillOn(at)) return;
        const int v = chan ? 0 : std::clamp(typed, 0, 100);
        editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.gat[size_t(s)] = uint8_t(v);
            return true;
        });
    };
    desk().openPopup(makeGatePopup(lane().gat[size_t(s)], 0, "Channel", "", std::move(apply), cell, desk().width()));
}

// The Gate box, shared by the Piano Roll and the Arpeggiator; a value of 0 shows an empty field (the
// channel's gate in the Piano Roll).
std::unique_ptr<gemui::Widget> makeGatePopup(int value, int min, std::string chanLabel, std::string chanTip,
                                             std::function<void(bool chan, int value)> apply, const Rect& anchor,
                                             int deskW) {
    ValuePopup::Spec spec;
    spec.title = "Gate";
    spec.min = min;
    spec.max = 100;
    spec.value = value;
    spec.text = value ? std::to_string(value) : "";
    spec.textW = 36;
    spec.suffix = "%";
    spec.chanLabel = std::move(chanLabel);
    spec.chanTip = std::move(chanTip);
    spec.fallback = min;
    spec.apply = [apply = std::move(apply)](bool chan, const std::string& t) {
        if (apply) apply(chan, parseIntJs(t).value_or(0));
    };
    return std::make_unique<ValuePopup>(std::move(spec), anchor, deskW);
}

// panPopup: pan of step s from -10 to +10, stored as v·10 + 101 (0 = the channel's pan, also Center), so that a typed
// 0 is an explicit centre. The centre shows its 0 too (24/10/2026, the field was empty).
void SeqWindow::openPan(const Rect& cell, int s) {
    desk().closePopups();
    const int stored = lane().pnr[size_t(s)];
    const int cur0 = stored ? int(std::lround((stored - ymseq::kPanCenter) / 10.0)) : 0;
    ValuePopup::Spec spec;
    spec.title = "Pan";
    spec.min = -10;
    spec.max = 10;
    spec.value = cur0;
    spec.text = std::to_string(cur0);
    spec.textW = 42;
    spec.chanLabel = "Center";
    spec.apply = [this, s, at = stepTarget()](bool chan, const std::string& t) {
        if (!stillOn(at)) return;
        const int v = chan ? 0 : std::clamp(parseIntJs(t).value_or(0), -10, 10) * 10 + ymseq::kPanCenter;
        editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.pnr[size_t(s)] = uint8_t(v);
            return true;
        });
    };
    desk().openPopup(std::make_unique<ValuePopup>(std::move(spec), cell, desk().width()));
}

void SeqWindow::openCmdValue(Rect cell, int s, ymengine::SeqCmd k) {
    // Rows of their own of the eleventh and twelfth DAW tests: DLY (Dxx, a tick of the line from 1, item 139),
    // CUT (Cxx, a tick of the line from 0, item 140), the restart tick of ENV (Rxx, from 0, item 146),
    // SMP (Oxx, item 152), TUN (Fxx in signed cents, item 153) and TIK (Sxx, the ticks of a line, out of
    // the CMD row). The slider of the ticks spans the line at the current tempo, and a tick typed beyond it is
    // brought back to the last one, as the slider (Indus, 30/10/2026 03:37). None takes the command out of the
    // step. The Note cut box has Fade, the 5 ms fade of every CUT in 16 to 64 channels.
    using ymengine::SeqCmd;
    desk().closePopups();
    const uint16_t cur0 = lane().cmdAt(k, s);
    ValuePopup::Spec spec;
    int start = 0, shift = 0;  // value to start from; stored value = shown value + shift
    int hi = 255;              // highest value typed
    switch (k) {
    case SeqCmd::Offset:
        spec.title = "Sample offset";
        spec.titleTip = "The DMA sample of this step starts this far in, in steps of 256 frames";
        spec.min = 0;
        spec.max = 255;
        break;
    case SeqCmd::Speed:
        spec.title = "Ticks per line";
        spec.titleTip = "Replay ticks of each line from this step on, for every track (Ticks timing)";
        spec.min = 1;
        spec.max = ymengine::kSpeedMax;
        start = std::clamp(int(st().global.speed), 1, ymengine::kSpeedMax);
        hi = ymengine::kSpeedMax;
        break;
    case SeqCmd::Insert:  // FX and SND: from the track's, in %
    case SeqCmd::Send:
        spec.title = k == SeqCmd::Insert ? "Insert" : "Send";
        spec.titleTip = k == SeqCmd::Insert
                            ? "How much of the track goes through its effects (TRACK FX) from this step on, until the "
                              "next FX"
                            : "How much of the track goes to the send bus (MASTER FX) from this step on, until the "
                              "next SND";
        spec.min = 0;
        spec.max = ymengine::kMixCmdMax;
        spec.suffix = "%";
        start = k == SeqCmd::Insert
                    ? int(std::lround(100 * st().tracks[size_t(cur())].patch.fx.mix))
                    : m_.iv(cur(), plugin::Track::Send);
        hi = ymengine::kMixCmdMax;
        break;
    case SeqCmd::Fine:
        spec.title = "Fine tune";
        spec.titleTip = "Tuning of the track in cents from this step on, until the next TUN";
        spec.min = -kFineShown;
        spec.max = kFineShown;
        shift = ymengine::kFineCmdCenter;
        hi = kFineShown;
        break;
    default: {
        spec.title = k == SeqCmd::Delay ? "Note delay" : k == SeqCmd::Cut ? "Note cut" : "Envelope restart";
        spec.titleTip = k == SeqCmd::Delay ? "The notes of this step start at this tick of the line"
                        : k == SeqCmd::Cut ? "The notes of this step stop at this tick of the line (0: at once)"
                                           : "The envelope restarts at this tick of the line (0: at once)";
        spec.min = k == SeqCmd::Delay ? 1 : 0;
        spec.max = std::clamp(lineTicks() - 1, spec.min, 255);
        start = lineTicks() / 2;
        hi = spec.max;
        if (k == SeqCmd::Cut) {
            spec.toggle = "Fade";
            spec.toggleOn = st().global.cutFade;
            spec.toggleEnabled = !m_.mode3();
            spec.toggleTip = !m_.mode3() ? "Fade: every CUT of the project fades out, without a click"
                                         : "Fade: 16 to 64 ch only (Authentic 3ch and Multi-PSG cut as an Atari does)";
            spec.onToggle = [this](bool on) {
                edit([on](plugin::NonParamState& g) { g.global.cutFade = on; });
            };
            // Length of the fade, 5 ms by default (Indus, 01/11/2026 11:26).
            spec.toggleMask = "999 ms";
            spec.toggleMin = 1;
            spec.toggleMax = ymengine::kCutFadeMsMax;
            spec.toggleValue = st().global.cutFadeMs;
            spec.toggleValueTip = "Length of the fade of every CUT, in milliseconds (1 to 100, 5 by default)";
            spec.onToggleValue = [this](int ms) {
                edit([ms](plugin::NonParamState& g) { g.global.cutFadeMs = uint8_t(ms); });
            };
        }
        break;
    }
    }
    const int shown = cur0 ? int(ymengine::seqCmdParam(cur0)) - shift : start;
    spec.value = std::clamp(shown, spec.min, spec.max);
    spec.text = std::to_string(cur0 ? std::clamp(shown, spec.min, hi) : spec.value);
    spec.textW = 36;
    spec.rangeTip = "Drag to choose the value";
    spec.textTip = "Type a value";
    spec.chanLabel = "None";
    spec.chanTip = "Take this command out of the step";
    spec.setTip = "Write this command into the step";
    spec.fallback = spec.min;
    spec.apply = [this, s, k, lo = spec.min, hi, shift, at = stepTarget()](bool none, const std::string& t) {
        if (!stillOn(at)) return;
        const auto v = parseIntJs(t);
        editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            if (none || !v) {
                l.clearCmd(k, s);
                // FX and SND: the effects of the cell go with it.
                if (k == SeqCmd::Insert) l.clearCmd(SeqCmd::FxSet, s);
                if (k == SeqCmd::Send) l.clearCmd(SeqCmd::MasterSet, s);
            } else {
                l.setCmd(s, ymengine::seqCmd(k, uint8_t(std::clamp(*v, lo, hi) + shift)));
            }
            return true;
        });
    };
    desk().openPopup(std::make_unique<ValuePopup>(std::move(spec), cell, desk().width()));
}

void SeqWindow::openBpm(const Rect& cell, int s) {
    // BPM row of the pattern (Txx from 32, item 133; shared by the tracks, item 150).
    desk().closePopups();
    const int cur0 = proj().cur().bpm[size_t(s)];
    ValuePopup::Spec spec;
    spec.title = "BPM";
    spec.titleTip = "Tempo of every track from this step on, until the next BPM (standalone application, BPM timing)";
    spec.min = ymengine::kTempoCmdMin;
    spec.max = 255;
    spec.value = std::clamp(cur0 ? cur0 : int(std::lround(m_.pv(plugin::Global::FreeTempo))), spec.min, spec.max);
    spec.text = std::to_string(cur0 ? cur0 : spec.value);
    spec.textW = 36;
    spec.rangeTip = "Drag to choose the value";
    spec.textTip = "Type a value";
    spec.chanLabel = "None";
    spec.chanTip = "Take this tempo out of the step";
    spec.setTip = "Write this tempo into the step, for every track";
    spec.fallback = spec.min;
    spec.apply = [this, s, p0 = proj().current](bool none, const std::string& t) {
        if (proj().current != p0) return;  // the row of every track: only the pattern counts
        const auto v = parseIntJs(t);
        setBpm(s, none || !v ? 0 : std::clamp(*v, ymengine::kTempoCmdMin, 255));
    };
    desk().openPopup(std::make_unique<ValuePopup>(std::move(spec), cell, desk().width()));
}

// « Value… » in the menu of an automation point (Indus, 18/11/2026: « une entrée pour pouvoir sélectionner la valeur
// comme avec les commandes du piano roll », the same box for the same command).
void SeqWindow::openAutoValue(const Rect& anchor, int param, float value, std::function<void(float)> set,
                              std::function<void()> remove) {
    desk().closePopups();
    if (param != ymseq::kAutoTempo && (param < 0 || param >= plugin::kParamCount)) return;
    if (param == ymseq::kAutoTempo) {
        // The BPM box of the pattern row, on the Song's range; None takes the point out.
        ValuePopup::Spec spec;
        spec.title = "BPM";
        spec.titleTip = "Tempo of the Song from this point on";
        spec.min = ymseq::kSongBpmMin;
        spec.max = ymseq::kSongBpmMax;
        spec.value = std::clamp(int(std::lround(value)), spec.min, spec.max);
        spec.text = std::to_string(spec.value);
        spec.rangeTip = "Drag to choose the value";
        spec.textTip = "Type a value";
        spec.chanLabel = "None";
        spec.chanTip = "Take this point out of the curve";
        spec.setTip = "Give this value to the point";
        spec.fallback = spec.min;
        spec.apply = [set, remove](bool none, const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (none) {
                if (remove) remove();
            } else if (v && set) {
                set(float(std::clamp(std::lround(*v), long(ymseq::kSongBpmMin), long(ymseq::kSongBpmMax))));
            }
        };
        desk().openPopup(std::make_unique<ValuePopup>(std::move(spec), anchor, desk().width()));
        return;
    }
    const plugin::ParamSpec& ps = plugin::paramSpec(param);
    if (ps.track >= 0 && ps.field == int(plugin::Track::Volume)) {
        // The VOL box (0-15), live as in the Piano Roll.
        SliderPopupSpec spec;
        spec.value = std::clamp(int(std::lround(value)), 0, 15);
        spec.set = [set](int v) {
            if (set) set(float(v));
        };
        desk().openPopup(makeSliderPopup(std::move(spec), anchor, desk().width(), desk().height()));
        return;
    }
    if (ps.kind == plugin::ParamKind::Bool || ps.kind == plugin::ParamKind::Choice) {
        // A list of the values, the current one marked.
        static constexpr std::string_view offOn[] = {"Off", "On"};
        const std::span<const std::string_view> labels =
            ps.kind == plugin::ParamKind::Bool ? std::span<const std::string_view>(offOn) : ps.choices;
        std::vector<gemui::MenuItem> list;
        const int now = int(std::lround(value));
        for (int i = 0; i < int(labels.size()); ++i) {
            gemui::MenuItem m;
            m.label = std::string(labels[size_t(i)]);
            m.raw = ps.kind == plugin::ParamKind::Choice;  // names of the host, not translated
            m.checkable = true;
            m.marked = i == now;
            m.pick = [set, i] {
                if (set) set(float(i));
            };
            list.push_back(std::move(m));
        }
        gemui::MenuList::open(desk(), std::move(list), -1, {double(anchor.x), double(anchor.y), double(anchor.w), double(anchor.h)}, false);
        return;
    }
    // The parameter's name without its track ("T1 Gate": "Gate"), as in the Automate menu.
    std::string name = ps.name;
    if (const size_t sp = name.find(' '); ps.track >= 0 && sp != std::string::npos && name[0] == 'T' && sp > 1 &&
                                          std::all_of(name.begin() + 1, name.begin() + long(sp), ::isdigit))
        name.erase(0, sp + 1);
    ValuePopup::Spec spec;
    spec.title = name;
    spec.titleTip = "Value of the parameter from this point on";
    // A float on a small range keeps its decimals: the slider runs in tenths or hundredths.
    int dec = 0;
    if (ps.kind == plugin::ParamKind::Float) {
        const double span = double(ps.max) - double(ps.min);
        dec = ps.step >= 1 ? 0 : ps.step >= 0.1f ? 1 : ps.step > 0 ? 2 : span <= 2 ? 2 : span <= 20 ? 1 : 0;
    }
    const double sc = std::pow(10.0, dec);
    spec.decimals = dec;
    spec.min = int(std::lround(ps.min * sc));
    spec.max = int(std::lround(ps.max * sc));
    spec.value = std::clamp(int(std::lround(value * sc)), spec.min, spec.max);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", dec, double(spec.value) / sc);
    spec.text = buf;
    spec.textW = std::max(36, int(Font::width(std::to_string(spec.max), 16)) + 12);
    if (!ps.unit.empty()) spec.suffix = std::string(ps.unit);
    spec.rangeTip = "Drag to choose the value";
    spec.textTip = "Type a value";
    spec.chanLabel = "Remove";
    spec.chanTip = "Take this point out of the curve";
    spec.setTip = "Give this value to the point";
    spec.fallback = std::clamp(0, spec.min, spec.max);
    spec.apply = [set, remove, param](bool rm, const std::string& t) {
        if (rm) {
            if (remove) remove();
            return;
        }
        const auto v = gemui::typedNumber(t);
        if (v && set) set(plugin::clampToSpec(plugin::paramSpec(param), float(*v)));
    };
    desk().openPopup(std::make_unique<ValuePopup>(std::move(spec), anchor, desk().width()));
}

void SeqWindow::setBpm(int s, int bpm) {
    // Like editLane: one undo step, taken at the first change of the gesture.
    std::optional<UndoEntry> armed;
    if (undoArmed_) armed = patternEntry(proj().current);
    edit([s, bpm](plugin::NonParamState& st) { st.seq.cur().bpm[size_t(s)] = uint8_t(bpm); });
    if (armed && !(*armed == patternEntry(proj().current))) {
        ses().undo.push(std::move(*armed));
        undoArmed_ = false;
    }
}

// ------------------------------------------------------------------------------------------- Euclidean generator

namespace {

// Lengths of the notes offered (point 6): kind and steps.
struct EuclidLengthChoice {
    const char* label;
    ymseq::EuclidLength kind;
    int steps;
};
constexpr std::array<EuclidLengthChoice, 6> kEuclidLengths = {{{"1 step", ymseq::EuclidLength::Step, 1},
                                                                {"To next hit", ymseq::EuclidLength::ToNext, 0},
                                                                {"2 steps", ymseq::EuclidLength::Steps, 2},
                                                                {"3 steps", ymseq::EuclidLength::Steps, 3},
                                                                {"4 steps", ymseq::EuclidLength::Steps, 4},
                                                                {"8 steps", ymseq::EuclidLength::Steps, 8}}};
constexpr std::array<const char*, 3> kEuclidAccents = {"Strong", "Medium", "Soft"};
constexpr std::array<int, 4> kEuclidChances = {100, 75, 50, 25};
constexpr int kEuclidMaxVel = 8, kEuclidMaxSwing = 12, kEuclidMaxTracks = 8, kEuclidMaxOffset = 16;

// A favourite rhythm (point 12): steps, pulses, rotation; saved in the preference "euclidFavourites" as
// "s,p,r;s,p,r".
struct EuclidFavourite {
    int steps = 16, pulses = 4, rotate = 0;
    bool operator==(const EuclidFavourite&) const = default;
};
// Favourites text "s,p,r;s,p,r" read and written; malformed entries are skipped.
std::vector<EuclidFavourite> parseFavourites(const std::string& t) {
    std::vector<EuclidFavourite> out;
    size_t a = 0;
    while (a < t.size()) {
        size_t b = t.find(';', a);
        if (b == std::string::npos) b = t.size();
        EuclidFavourite f;
        if (std::sscanf(t.substr(a, b - a).c_str(), "%d,%d,%d", &f.steps, &f.pulses, &f.rotate) == 3 &&
            f.steps >= ymseq::kEuclidMinSteps && f.steps <= ymseq::kEuclidMaxSteps && f.pulses >= 1 &&
            f.pulses <= f.steps && f.rotate >= 0 && f.rotate < f.steps)
            out.push_back(f);
        a = b + 1;
    }
    return out;
}
std::string favouritesText(const std::vector<EuclidFavourite>& v) {
    std::string t;
    for (const EuclidFavourite& f : v) {
        if (!t.empty()) t += ';';
        t += std::to_string(f.steps) + "," + std::to_string(f.pulses) + "," + std::to_string(f.rotate);
    }
    return t;
}
// Menu label of a favourite: "E(pulses,steps)", its rotation and the known name of that rhythm, if any.
std::string favouriteLabel(const EuclidFavourite& f) {
    const std::string_view nm = ymseq::euclidName(f.pulses, f.steps);
    return "E(" + std::to_string(f.pulses) + "," + std::to_string(f.steps) + ")" +
           (f.rotate ? " +" + std::to_string(f.rotate) : "") + (nm.empty() ? "" : " " + std::string(nm));
}

// The semitones of the Notes field (point 8): numbers above the layer's note, separated by spaces or commas;
// at most eight, -24 to +24.
std::vector<int> parseIntervals(const std::string& t) {
    std::vector<int> out;
    const char* s = t.c_str();
    while (*s && out.size() < 8) {
        while (*s == ' ' || *s == ',' || *s == ';') ++s;
        if (!*s) break;
        char* end = nullptr;
        const long v = std::strtol(s, &end, 10);
        if (end == s) break;
        out.push_back(int(std::clamp<long>(v, -24, 24)));
        s = end;
    }
    return out;
}

// Euclidean generator box (euclidBtn.onclick). Its controls are public: openEuclid wires and places them. onDestroy
// runs when the desktop destroys the box, so that SeqWindow::euclidSync_, which points into it, is cleared; the timer
// of Listen stops with it.
class EuclidBox : public gemui::FloatWindow {
public:
    EuclidBox(gemui::Desktop& d, std::function<void(EuclidBox*)> onDestroy)
        : desk_(&d), onDestroy_(std::move(onDestroy)) {}
    ~EuclidBox() override {
        desk_->cancel(timer);
        if (onDestroy_) onDestroy_(this);
    }

    Text name{"", 12, colors::kHint};
    Text layerLabel{"Layer", 16};
    std::array<Button, ymseq::kEuclidLayers> tabs{Button{"1"}, Button{"2"}, Button{"3"}, Button{"4"}};
    std::array<gemui::CheckBox, ymseq::kEuclidLayers> layerOn{};  // each layer played
    std::array<Text, 4> labels{Text{"Steps", 16}, Text{"Pulses", 16}, Text{"Rotate", 16}, Text{"Accents", 16}};
    std::array<Slider, 4> sliders;
    std::array<gemui::ValueField, 4> values;
    Button invert{"Invert"}, mirror{"Mirror"};
    EuclidCircle circle;
    EuclidPreview preview;
    Text target{"", 16};
    Button inst;
    // Options: Chance, Velocity, Swing on the left; Tracks and Offset on the right.
    std::array<Text, 5> optLabels{Text{"Chance", 16}, Text{"Velocity", 16}, Text{"Swing", 16}, Text{"Tracks", 16},
                                  Text{"Offset", 16}};
    std::array<Slider, 5> optSliders;
    std::array<gemui::ValueField, 5> optValues;
    Text accentLabel{"Accent", 16}, lengthLabel{"Length", 16}, notesLabel{"Notes", 16};
    Button accentBtn, lengthBtn, chord{"Chord"}, fill{"Fill"}, fillInst;
    gemui::TextField notes;
    Button merge{"Merge"}, rhythms{"Rhythms"}, listen{"Listen"}, undo{"Undo"}, apply{"Apply"};
    // A window moved like the Polymetry one, with OK and Cancel (Indus, 18/11/2026 12:11).
    Button cancel{"Cancel", Button::Style::Default}, ok{"OK"};

    // State of the box (variables of euclidBtn.onclick, and the layers).
    std::array<ymseq::EuclidLayer, ymseq::kEuclidLayers> layers{};
    std::array<bool, ymseq::kEuclidLayers> on{true, false, false, false};
    std::array<bool, ymseq::kEuclidLayers> pinned{};  // note chosen in the menu: it no longer follows the cursor
    int edited = 0;
    int refRow = 0;  // melodic: the cursor's row, which centres the note menu
    bool mergeOn = false, chordOn = false, fillOn = false, listening = false;
    int fillValue = 0, accent = 1, lengthIdx = 0;
    uint32_t seed = 1;
    gemui::Desktop::TimerId timer = 0;
    int playStep = 0, playCount = 0;
    std::optional<UndoEntry> afterApply;  // the pattern as Apply left it: Undo undoes it while it is unchanged
    // The undo step Apply pushed: Undo acts only while it is still the last one, not over another window's step that
    // left the pattern alone (review 22/11/2026, R59).
    std::optional<UndoEntry> applyStep;
    // Cancel: each lane an Apply wrote (pattern, track), as it was before the first one, and the tracks it
    // switched on. Only those lanes come back: the notes recorded meanwhile on the other tracks stay.
    std::map<std::pair<int, int>, ymseq::LanePtr> before;
    // Each of those lanes as every Apply left it: Cancel leaves a lane changed since (notes recorded or drawn
    // meanwhile) as it is (review 22/11/2026, R61). Every state is kept, not only the last one: after Apply, Apply and
    // an Undo the lane is as the first Apply left it, and Cancel still puts it back (non-regression 23/11/2026, N1).
    std::map<std::pair<int, int>, std::vector<ymseq::LanePtr>> wrote;
    std::vector<int> switchedOn;
    bool changed = true;  // the figure or its options changed since the last Apply: OK writes it

private:
    gemui::Desktop* desk_;
    std::function<void(EuclidBox*)> onDestroy_;
};

}  // namespace

// Euclid box: up to four layers of euclidean figures (steps, pulses, rotation, accents) written into the
// focused track, and optionally the next tracks of the same kind. Everything the box writes goes through edit() with
// one undo step per Apply; its own Undo takes back only that step, while the pattern is still as Apply left it.
void SeqWindow::openEuclid() {
    desk().closePopups();
    euclidWin_.reset();  // one generator at a time: opened again, it starts from the focused track
    const int gen = generator();
    const bool digid = gen == int(ymengine::Generator::Digidrum);
    const bool chip = gen == int(ymengine::Generator::Chipdrum);
    const bool mel = !drum();
    const int track0 = cur();
    const int N0 = length();
    const int smax = ymseq::kEuclidMaxSteps;  // the figure's length is its own (point 10)
    auto boxPtr = std::make_unique<EuclidBox>(desk(), [this](EuclidBox*) {
        euclidSync_ = nullptr;
        euclidListen_ = nullptr;
        euclidSame_ = nullptr;
        euclidRefresh_ = nullptr;
    });
    EuclidBox& b = *boxPtr;
    b.refRow = cursorRowOff();  // cursor position: centre of the list (70)
    for (ymseq::EuclidLayer& l : b.layers) {
        l.steps = std::min(16, std::max(ymseq::kEuclidMinSteps, N0));
        l.value = mel ? b.refRow : 0;
    }
    b.fillValue = mel ? b.refRow : 0;
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &b.name, &b.layerLabel, &b.invert, &b.mirror, &b.circle, &b.preview, &b.target,
             &b.inst, &b.accentLabel, &b.accentBtn, &b.lengthLabel, &b.lengthBtn, &b.notesLabel, &b.notes, &b.chord,
             &b.fill, &b.fillInst, &b.merge, &b.rhythms, &b.listen, &b.undo, &b.apply, &b.cancel, &b.ok})
        b.add(*w);
    b.setTitle("EUCLIDEAN GENERATOR");
    b.ok.setExit(true);
    b.ok.setId("euclidOk");
    b.cancel.setId("euclidCancel");
    b.ok.setTip("OK: write the figure into the track, unless it was just applied, and close the window");
    b.cancel.setTip("Cancel: put back the pattern as it was when the window opened, then close it");
    for (size_t i = 0; i < b.tabs.size(); ++i) {
        Button& t = b.tabs[i];
        b.add(t);
        t.setTip("Layer edited: up to four figures, each with its own note, played together");
        // Each layer's button in its colour, the circle's light tint of it (Color look only, Indus 18/11/2026).
        t.setTint(true, euclidHit(int(i), true));
        // Its check box beside it: the layer played or not (Indus, 18/11/2026 10:33); layer 1 always plays.
        gemui::CheckBox& c = b.layerOn[i];
        b.add(c);
        c.setTip(i == 0 ? "Layer 1 always plays" : "Play this layer: its hits add to those of the others");
        c.setEnabled(i > 0);
    }
    static const std::array<const char*, 4> tips = {
        "Length of the figure before it repeats", "Number of hits, spread as evenly as possible",
        "Shift the whole figure to the right", "A second euclidean figure raises the volume of those hits"};
    static const std::array<const char*, 4> labelTips = {
        "Length of the figure before it repeats, up to 64 steps whatever the track's length. Shorter than the track "
        "gives a polyrhythm.",
        "Number of hits, spread as evenly as possible", "Shift the whole figure to the right",
        "A second euclidean figure raises the volume of those hits"};
    for (size_t i = 0; i < 4; ++i) {
        b.add(b.labels[i]);
        b.add(b.sliders[i]);
        b.add(b.values[i]);
        b.labels[i].setTip(labelTips[i]);
        b.sliders[i].setTip(tips[i]);
        b.values[i].setMinChars(2);
        b.values[i].setMask("99");
    }
    static const std::array<const char*, 5> optTips = {
        "Chance of each hit to play (CND row): 100, 75, 50 or 25 %",
        "Random velocity: each hit's volume lowered at random by up to this much (VOL row)",
        "Swing: the hits on the odd steps start this many ticks late (DLY row)",
        "Apply to this many tracks from the focused one, those of the same kind",
        "Each further track's figure shifted this many more steps"};
    for (size_t i = 0; i < 5; ++i) {
        b.add(b.optLabels[i]);
        b.add(b.optSliders[i]);
        b.add(b.optValues[i]);
        b.optLabels[i].setTip(optTips[i]);
        b.optSliders[i].setTip(optTips[i]);
        b.optValues[i].setMinChars(i == 0 ? 4 : 2);
        b.optValues[i].setMask(i == 0 ? "999%" : "99");
    }
    b.optSliders[0].setRange(0, 3, 1);
    b.optSliders[1].setRange(0, kEuclidMaxVel, 1);
    b.optSliders[2].setRange(0, kEuclidMaxSwing, 1);
    b.optSliders[3].setRange(1, kEuclidMaxTracks, 1);
    b.optSliders[4].setRange(0, kEuclidMaxOffset, 1);
    b.optSliders[3].setValue(1);
    b.invert.setTip("Invert: the hits become rests and the rests hits");
    b.mirror.setTip("Mirror: the figure read backwards");
    b.accentBtn.setPopup(true);
    b.lengthBtn.setPopup(true);
    b.accentLabel.setTip("Accent curve: how much quieter the hits without an accent are");
    b.accentBtn.setTip("Accent curve: how much quieter the hits without an accent are");
    b.lengthLabel.setTip("Length of the notes: one step, up to the next hit, or a number of steps");
    b.lengthBtn.setTip("Length of the notes: one step, up to the next hit, or a number of steps");
    b.notesLabel.setTip("Notes played in turn by the hits of layer 1, in semitones above its note (0 4 7)");
    b.notes.setTip("Notes played in turn by the hits of layer 1, in semitones above its note (0 4 7)");
    b.notes.setLeftAligned(true);
    b.notes.setMaxChars(32);
    b.chord.setTip("Chord: the notes together on each hit, turning by one inversion from hit to hit");
    b.fill.setTip("Fill the rests with a second note");
    b.fillInst.setTip(mel ? "Note written on the rests" : digid ? "Digidrum slot written on the rests"
                                                           : "Drum written on the rests");
    b.inst.setTip(mel ? "Pitch written by the generator" : digid ? "Digidrum slot to trigger" : "Drum to trigger");
    b.merge.setTip("Merge: keep what is already written instead of clearing the track");
    b.rhythms.setTip("Pick a known rhythm or a favourite: its steps and pulses");
    b.undo.setTip("Undo the last Apply");
    b.apply.setTip("Write the figure into the track; the box stays open");
    b.target.setText(mel ? "Note" : digid ? "Slot" : "Instrument");
    b.undo.setEnabled(false);
    if (!mel) {  // notes, chords and lengths are for the melodic tracks
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&b.lengthLabel, &b.lengthBtn, &b.notesLabel,
                                                                      &b.notes, &b.chord})
            w->setEnabled(false);
        b.lengthBtn.setTip("Drum tracks play each hit whole");
        b.notes.setTip("Drum tracks play one instrument per hit");
    }

    // The lambdas below capture the box by pointer: they belong to its own controls, or to euclidSync_, which the
    // box clears when it is destroyed.
    EuclidBox* bp = &b;
    auto valueName = [this, mel, digid](int v) {
        return mel ? absName(v + (trackOct() + 1) * 12)
               : digid ? (v ? "Slot " + std::to_string(v) : std::string("Chan"))
                       : std::string(ymseq::kDrumFullNames[size_t(std::clamp(v, 0, 7))]);
    };
    auto fitButton = [](Button& btn) {  // the button follows its label
        const Box ib = btn.box();
        if (ib.h > 0) btn.setBox({ib.x, ib.y, std::max(btn.naturalWidth(), 20.0), ib.h});
    };
    auto instLabel = [bp, valueName, fitButton] {
        bp->changed = true;
        bp->inst.setText(valueName(bp->layers[size_t(bp->edited)].value));
        bp->fillInst.setText(valueName(bp->fillValue));
        fitButton(bp->inst);
        fitButton(bp->fillInst);
    };
    // What Apply writes: the layers that play, the options.
    auto activeLayers = [bp] {
        std::vector<ymseq::EuclidLayer> v;
        for (size_t i = 0; i < bp->layers.size(); ++i)
            if (bp->on[i]) v.push_back(bp->layers[i]);
        return v;
    };
    auto options = [bp, mel] {
        ymseq::EuclidOptions o;
        o.probability = kEuclidChances[size_t(std::clamp(int(bp->optSliders[0].value()), 0, 3))];
        o.velRandom = int(bp->optSliders[1].value());
        o.swing = int(bp->optSliders[2].value());
        o.accent = ymseq::EuclidAccent(std::clamp(bp->accent, 0, 2));
        const EuclidLengthChoice& lc = kEuclidLengths[size_t(bp->lengthIdx)];
        o.length = lc.kind;
        o.lengthSteps = std::max(1, lc.steps);
        if (mel) {
            for (int iv : parseIntervals(bp->notes.text())) o.notes.push_back(bp->layers[0].value + iv);
            o.chord = bp->chordOn && !o.notes.empty();
        }
        o.fill = bp->fillOn;
        o.fillValue = bp->fillValue;
        o.seed = bp->seed;
        return o;
    };
    auto draw = [bp, activeLayers] {
        ymseq::EuclidLayer& L = bp->layers[size_t(bp->edited)];
        Slider &es2 = bp->sliders[0], &ep2 = bp->sliders[1], &er2 = bp->sliders[2], &ea2 = bp->sliders[3];
        const int S0 = int(es2.value());
        ep2.setRange(1, S0, 1);  // no more hits than steps
        if (ep2.value() > S0) ep2.setValue(S0);
        er2.setRange(0, std::max(0, S0 - 1), 1);
        if (er2.value() > er2.max()) er2.setValue(er2.max());
        const int count = L.invert ? S0 - int(ep2.value()) : int(ep2.value());
        ea2.setRange(0, std::max(0, count), 1);  // no more accents than hits
        if (ea2.value() > ea2.max()) ea2.setValue(ea2.max());
        L.steps = S0;
        L.pulses = int(ep2.value());
        L.rotate = int(er2.value());
        L.accents = int(ea2.value());
        const ymseq::EuclidFigure f = L.figure();
        bp->changed = true;
        bp->values[0].setText(std::to_string(f.steps));
        bp->values[1].setText(std::to_string(f.pulses));
        bp->values[2].setText(std::to_string(f.rotate));
        bp->values[3].setText(std::to_string(L.accents));
        const std::string_view nm = ymseq::euclidName(f.pulses, f.steps);
        bp->name.setText("E(" + std::to_string(f.pulses) + "," + std::to_string(f.steps) + ")" +
                         (nm.empty() ? "" : " - " + std::string(nm)));
        std::vector<EuclidShown> shown;
        for (size_t i = 0; i < bp->layers.size(); ++i)
            if (bp->on[i] || int(i) == bp->edited)
                shown.push_back({bp->layers[i].figure(), bp->on[i], int(i) == bp->edited, int(i)});
        bp->preview.set(shown);
        bp->circle.set(shown);
        for (size_t i = 0; i < bp->tabs.size(); ++i) {
            bp->tabs[i].setOn(int(i) == bp->edited);
            bp->tabs[i].setLookOff(!bp->on[i]);  // a layer not played greyed, still chosen by a click
            bp->layerOn[i].setChecked(bp->on[i]);
        }
        bp->invert.setOn(L.invert);
        bp->mirror.setOn(L.mirror);
        bp->optValues[0].setText(std::to_string(kEuclidChances[size_t(int(bp->optSliders[0].value()))]) + "%");
        for (size_t i = 1; i < 5; ++i) bp->optValues[i].setText(std::to_string(int(bp->optSliders[i].value())));
        bp->optSliders[4].setEnabled(bp->optSliders[3].value() > 1);
        bp->optValues[4].setEnabled(bp->optSliders[3].value() > 1);
        bp->chord.setOn(bp->chordOn);
        bp->fill.setOn(bp->fillOn);
        bp->fillInst.setEnabled(bp->fillOn);
        bp->merge.setOn(bp->mergeOn);
        bp->listen.setOn(bp->listening);  // pushed while it plays
        bp->listen.setIcon(bp->listening ? &icons::kSmallStop.bitmap() : &icons::kSmallPlay.bitmap());
        bp->listen.setTip(bp->listening ? "Stop the figure (Space)"
                                        : "Play the figure in a loop, without writing it, at the pattern's tempo (Space)");
        (void)activeLayers;
    };
    // The edited layer's settings shown by the sliders.
    auto loadLayer = [bp, draw, instLabel] {
        const ymseq::EuclidLayer L = bp->layers[size_t(bp->edited)];  // a copy: draw() writes the sliders back
        bp->sliders[0].setValue(L.steps);
        draw();  // the ranges follow the steps
        bp->sliders[1].setValue(L.pulses);
        bp->sliders[2].setValue(L.rotate);
        draw();
        bp->sliders[3].setValue(L.accents);
        draw();
        instLabel();
    };
    auto setLabels = [bp, fitButton] {
        bp->changed = true;
        bp->accentBtn.setText(kEuclidAccents[size_t(bp->accent)]);
        bp->lengthBtn.setText(kEuclidLengths[size_t(bp->lengthIdx)].label);
        fitButton(bp->accentBtn);
        fitButton(bp->lengthBtn);
    };
    // Sliders first set: 4 hits over 16 steps (or the track's length if shorter); then the box shows layer 1.
    b.sliders[0].setRange(ymseq::kEuclidMinSteps, smax, 1);
    b.sliders[1].setRange(1, smax, 1);
    b.sliders[2].setRange(0, smax - 1, 1);
    b.sliders[3].setRange(0, smax, 1);
    setLabels();
    loadLayer();
    if (mel)
        euclidSync_ = [this, bp, instLabel] {  // wheel or slider: the notes not chosen in the menu follow
            const int r = cursorRowOff();
            bp->refRow = r;
            for (size_t i = 0; i < bp->layers.size(); ++i)
                if (!bp->pinned[i]) bp->layers[i].value = r;
            instLabel();
        };
    for (size_t i = 0; i < 4; ++i) {
        b.sliders[i].onChange = [draw](double) { draw(); };
        b.values[i].onCommit = [bp, i, draw](const std::string& txt) {  // direct entry of the value
            const auto n = parseIntJs(txt);
            if (!n) return false;
            Slider& sl = bp->sliders[i];
            sl.setValue(std::clamp(double(*n), sl.min(), sl.max()));
            draw();
            return true;
        };
    }
    for (size_t i = 0; i < 5; ++i) {
        b.optSliders[i].onChange = [draw](double) { draw(); };
        b.optValues[i].onCommit = [bp, i, draw](const std::string& txt) {
            const auto n = parseIntJs(txt);
            if (!n) return false;
            Slider& sl = bp->optSliders[i];
            int v = *n;
            if (i == 0) {  // a percentage: the nearest of 100, 75, 50, 25
                int best = 0;
                for (int k = 1; k < 4; ++k)
                    if (std::abs(kEuclidChances[size_t(k)] - v) < std::abs(kEuclidChances[size_t(best)] - v)) best = k;
                v = best;
            }
            sl.setValue(std::clamp(double(v), sl.min(), sl.max()));
            draw();
            return true;
        };
    }
    for (size_t i = 0; i < b.tabs.size(); ++i)
        b.tabs[i].onClick = [bp, i, loadLayer] {
            bp->edited = int(i);
            loadLayer();
        };
    // Layer switches: plays, inverted, mirrored; each redraws the preview.
    for (size_t i = 1; i < b.layerOn.size(); ++i)
        b.layerOn[i].onChange = [bp, draw, i](bool on) {
            bp->on[i] = on;
            draw();
        };
    b.invert.onClick = [bp, draw] {
        bp->layers[size_t(bp->edited)].invert = !bp->layers[size_t(bp->edited)].invert;
        draw();
    };
    b.mirror.onClick = [bp, draw] {
        bp->layers[size_t(bp->edited)].mirror = !bp->layers[size_t(bp->edited)].mirror;
        draw();
    };
    // Menu of the notes (the grid cursor, plus one octave on either side) or of the instruments; pick(v) takes it.
    auto valueMenu = [this, bp, mel, digid, valueName](int current, const Box& over, std::function<void(int)> pick) {
        std::vector<gemui::MenuItem> items;
        int checked = -1;
        if (mel) {
            const int base = (trackOct() + 1) * 12;
            for (int n = bp->refRow + 12; n >= bp->refRow - 12; --n) {
                const int abs = n + base;
                if (abs < ymseq::kPlayLow || abs > ymseq::kMapHigh) continue;  // out of the chip's range
                if (n == current) checked = int(items.size());
                gemui::MenuItem m;
                m.label = absName(abs);
                m.pick = [pick, n] { pick(n); };
                items.push_back(std::move(m));
            }
        } else {
            for (int k = 0; k < (digid ? 9 : 8); ++k) {
                gemui::MenuItem m;
                m.label = valueName(k);
                m.pick = [pick, k] { pick(k); };
                items.push_back(std::move(m));
            }
            checked = current;
        }
        // The menu opens over the box, which stays open (item 154: it closed the box, and the pick was lost).
        gemui::MenuList::openOver(desk(), std::move(items), checked, over);
    };
    // Note (or instrument) of the layer edited, and that of the rests (Fill).
    b.inst.onClick = [bp, valueMenu, instLabel] {
        valueMenu(bp->layers[size_t(bp->edited)].value, bp->inst.box(), [bp, instLabel](int v) {
            bp->layers[size_t(bp->edited)].value = v;
            bp->pinned[size_t(bp->edited)] = true;  // explicit choice: no longer follows
            instLabel();
        });
    };
    b.fillInst.onClick = [bp, valueMenu, instLabel] {
        valueMenu(bp->fillValue, bp->fillInst.box(), [bp, instLabel](int v) {
            bp->fillValue = v;
            instLabel();
        });
    };
    // Accent curve and note length menus.
    b.accentBtn.onClick = [this, bp, setLabels] {
        std::vector<gemui::MenuItem> items;
        for (int k = 0; k < 3; ++k) {
            gemui::MenuItem m;
            m.label = kEuclidAccents[size_t(k)];
            m.pick = [bp, k, setLabels] {
                bp->accent = k;
                setLabels();
            };
            items.push_back(std::move(m));
        }
        gemui::MenuList::openOver(desk(), std::move(items), bp->accent, bp->accentBtn.box());
    };
    b.lengthBtn.onClick = [this, bp, setLabels] {
        std::vector<gemui::MenuItem> items;
        for (int k = 0; k < int(kEuclidLengths.size()); ++k) {
            gemui::MenuItem m;
            m.label = kEuclidLengths[size_t(k)].label;
            m.pick = [bp, k, setLabels] {
                bp->lengthIdx = k;
                setLabels();
            };
            items.push_back(std::move(m));
        }
        gemui::MenuList::openOver(desk(), std::move(items), bp->lengthIdx, bp->lengthBtn.box());
    };
    // Chord, Fill and Merge switches.
    b.chord.onClick = [bp, draw] {
        bp->chordOn = !bp->chordOn;
        draw();
    };
    b.fill.onClick = [bp, draw] {
        bp->fillOn = !bp->fillOn;
        draw();
    };
    b.merge.onClick = [bp, draw] {
        bp->mergeOn = !bp->mergeOn;
        draw();
    };
    // Rhythms: the known rhythms and the favourites (add, remove), which set steps and pulses.
    b.rhythms.onClick = [this, bp, loadLayer] {
        // Favourites first (point 12), then the known rhythms (twelfth DAW test, item 157), by length then
        // pulses; a figure is as long as it likes (point 10).
        std::vector<gemui::MenuItem> items;
        int checked = -1;
        const ymseq::EuclidLayer& L = bp->layers[size_t(bp->edited)];
        const EuclidFavourite now{L.steps, L.pulses, L.rotate};
        const std::vector<EuclidFavourite> favs = parseFavourites(m_.host_.preference("euclidFavourites", ""));
        auto take = [bp, loadLayer](int steps, int pulses, int rotate) {
            ymseq::EuclidLayer& l = bp->layers[size_t(bp->edited)];
            l.steps = steps;
            l.pulses = pulses;
            l.rotate = rotate;
            loadLayer();
        };
        {
            gemui::MenuItem m;
            m.label = "Add to favourites";
            m.tip = "Keep this figure (steps, pulses, rotation) at the top of this menu";
            if (std::find(favs.begin(), favs.end(), now) != favs.end()) {
                m.disabled = true;
                m.why = "Already a favourite";
            } else {
                m.pick = [this, favs, now] {
                    std::vector<EuclidFavourite> v = favs;
                    v.push_back(now);
                    if (v.size() > 16) v.erase(v.begin());
                    m_.host_.setPreference("euclidFavourites", favouritesText(v));
                };
            }
            items.push_back(std::move(m));
        }
        for (const EuclidFavourite& f : favs) {
            gemui::MenuItem m;
            m.label = favouriteLabel(f);
            m.raw = true;
            m.pick = [take, f] { take(f.steps, f.pulses, f.rotate); };
            if (f == now) checked = int(items.size());
            items.push_back(std::move(m));
        }
        {
            gemui::MenuItem m;
            m.label = "Remove favourite";
            if (favs.empty()) {
                m.disabled = true;
                m.why = "No favourite yet";
            }
            for (size_t k = 0; k < favs.size(); ++k) {
                gemui::MenuItem r;
                r.label = favouriteLabel(favs[k]);
                r.raw = true;
                r.pick = [this, favs, k] {
                    std::vector<EuclidFavourite> v = favs;
                    v.erase(v.begin() + std::ptrdiff_t(k));
                    m_.host_.setPreference("euclidFavourites", favouritesText(v));
                };
                m.sub.push_back(std::move(r));
            }
            items.push_back(std::move(m));
        }
        gemui::MenuItem sep;
        sep.separator = true;
        items.push_back(std::move(sep));
        std::vector<ymseq::EuclidRhythm> list(ymseq::kEuclidRhythms.begin(), ymseq::kEuclidRhythms.end());
        std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b2) {
            return a.steps != b2.steps ? a.steps < b2.steps : a.pulses < b2.pulses;
        });
        for (const ymseq::EuclidRhythm& r : list) {
            gemui::MenuItem m;
            m.label = "E(" + std::to_string(r.pulses) + "," + std::to_string(r.steps) + ") " + std::string(r.name);
            m.pick = [take, r] { take(r.steps, r.pulses, 0); };
            if (checked < 0 && r.steps == L.steps && r.pulses == L.pulses) checked = int(items.size());
            items.push_back(std::move(m));
        }
        checked = gemui::MenuItem::pickIndex(items, checked);  // after the submenus and the rule
        gemui::MenuList::openOver(desk(), std::move(items), checked, bp->rhythms.box());
    };
    // The box was built for the kind of track focused when it opened (note or instrument, its rows): another track
    // focused since (automation, MIDI), before Apply or under its confirmation, is not written with them.
    auto kindOf = [this](int t) {
        const int g = int(plugin::effectiveGenerator(m_.values_, t));
        return g == int(ymengine::Generator::Digidrum) ? 2 : g == int(ymengine::Generator::Chipdrum) ? 1 : 0;
    };
    const int kind0 = digid ? 2 : chip ? 1 : 0;
    auto sameTrack = [this, kindOf, kind0, track0] { return cur() == track0 && kindOf(cur()) == kind0; };
    const ymseq::EuclidTarget target = mel     ? ymseq::EuclidTarget::Melodic
                                       : digid ? ymseq::EuclidTarget::Digidrum
                                               : ymseq::EuclidTarget::Chipdrum;
    // Listen (point 2): what Apply would write into the focused track, played step by step at the tempo,
    // in a loop; nothing written.
    auto listenStep = std::make_shared<std::function<void()>>();
    // The function reaches itself through a weak pointer (the box's Listen button holds the only strong one).
    *listenStep = [this, bp, activeLayers, options, target, self = std::weak_ptr(listenStep)] {
        bp->timer = 0;
        if (!bp->listening) return;
        ymseq::Lane scratch;
        const ymseq::EditContext ctx = context();
        ymseq::LaneEditor ed(scratch, ctx);
        ymseq::euclidApply(ed, scratch, activeLayers(), target, options(), false);
        const int n = std::max(1, ed.length());
        const int s = bp->playStep % n;
        bp->preview.setPlay(s);
        bp->circle.setPlay(s);
        const size_t u = size_t(s);
        if (scratch.pat[u] >= 0) {
            // CND 5-7: the hit plays one time in four, two or three (a counter of the loop's hits).
            const int c = scratch.cnd[u];
            const int pct = c == 5 ? 25 : c == 6 ? 50 : c == 7 ? 75 : 100;
            const uint32_t h = uint32_t(bp->playCount++) * 2654435761u >> 16;
            // At the hit's VOL (Indus, 18/11/2026 07:45): an accent heard louder, chip drums included.
            const int vel = (std::clamp(int(scratch.vol[u]), 0, 15) * 127 + 7) / 15;
            if (pct >= 100 || int(h % 100) < pct)
                playPitch(drum() ? scratch.pat[u]
                                 : (ymseq::octaveOf(scratch.oct[u], trackOct()) + 1) * 12 + scratch.pat[u],
                          vel);
        }
        bp->playStep = (s + 1) % n;
        // As the sequencer plays the step: the pattern's tempo and the swing, or the Ticks timing.
        bp->timer = desk().after(euclidStepMs(s), [self] {
            if (auto f = self.lock()) (*f)();
        });
    };
    // Listen: plays the figure in a loop or stops it.
    euclidListen_ = [bp] {
        if (bp->listen.onClick) bp->listen.onClick();
    };
    b.listen.onClick = [this, bp, draw, listenStep] {
        bp->listening = !bp->listening;
        desk().cancel(bp->timer);
        if (bp->listening) {
            bp->playStep = 0;
            (*listenStep)();
        } else {
            bp->preview.setPlay(-1);
            bp->circle.setPlay(-1);
        }
        draw();
    };
    // The box's Undo can take back its Apply: the pattern as Apply left it, and Apply's step the last one on the Undo
    // side (review 22/11/2026, R59).
    const auto undoable = [this](const EuclidBox& eb) {
        if (!eb.afterApply || !eb.applyStep || *eb.applyStep == *eb.afterApply ||
            !(*eb.afterApply == patternEntry(proj().current)))
            return false;
        const auto& hist = ses().undo;
        const size_t n = hist.undoSize();
        if (n == 0) return false;
        const UndoEntry* top = nullptr;
        size_t k = 0;
        hist.forEach([&](const UndoEntry& e) {
            if (++k == n) top = &e;
        });
        return top && *top == *eb.applyStep;
    };
    b.undo.onClick = [this, bp, undoable] {
        // Undo only the box's own Apply, while the pattern is as it left it (one undo step) and its
        // step is the last one (R59).
        if (!undoable(*bp)) {
            bp->undo.setEnabled(false);
            return;
        }
        undo();
        bp->afterApply.reset();
        bp->undo.setEnabled(false);
    };
    // Apply: writes the active layers into the target tracks (asking first when notes already written would change),
    // one undo step for all of them.
    // `then` runs once the figure is written (OK closes the window with it).
    auto applyThen = [this, bp, activeLayers, options, target, mel, kindOf, kind0,
                      sameTrack](const std::function<void()>& then) {
        if (!sameTrack()) return;
        const std::vector<ymseq::EuclidLayer> layers = activeLayers();
        const ymseq::EuclidOptions base = options();
        const bool merge = bp->mergeOn;
        // The tracks written (point 7): the focused one and the next ones of the same kind, each figure
        // shifted `offset` steps further.
        const int count = int(bp->optSliders[3].value()), offset = int(bp->optSliders[4].value());
        const int nTracks = plugin::trackCount(m_.values_);
        std::vector<std::pair<int, int>> targets;  // track, shift
        for (int k = 0, t = cur(); k < count && t < nTracks; ++k, ++t)
            if (kindOf(t) == kind0) targets.push_back({t, k * offset});
        auto write = [this, bp, layers, base, targets, merge, sameTrack, target, then] {
            if (!sameTrack()) return;
            // Cancel: each lane written as it was before the window's first Apply into it.
            for (const auto& tk : targets)
                bp->before.try_emplace({proj().current, tk.first}, proj().cur().lanes[size_t(tk.first)]);
            bp->applyStep = patternEntry(proj().current);
            pushUndo();  // one undo step for every track written
            std::vector<ymseq::EditContext> ctxs;
            for (const auto& tk : targets) ctxs.push_back(contextOf(tk.first));
            edit([&](plugin::NonParamState& s) {
                ymseq::Pattern& p = s.seq.cur();
                for (size_t i = 0; i < targets.size(); ++i) {
                    ymseq::Lane& l = p.edit(targets[i].first);
                    ymseq::LaneEditor ed(l, ctxs[i]);
                    ymseq::EuclidOptions o = base;
                    o.shift = targets[i].second;
                    o.seed = base.seed + uint32_t(i) * 7919u;
                    ymseq::euclidApply(ed, l, layers, target, o, merge);
                }
                p.compact();
            });
            for (const auto& tk : targets)
                bp->wrote[{proj().current, tk.first}].push_back(proj().cur().lanes[size_t(tk.first)]);
            for (const auto& tk : targets)  // first notes: the tracks must sound
                if (!m_.iv(tk.first, plugin::Track::On)) {
                    m_.set(plugin::paramIndex(tk.first, plugin::Track::On), 1);
                    bp->switchedOn.push_back(tk.first);
                }
            ++bp->seed;  // the next Apply draws other velocities
            bp->afterApply = patternEntry(proj().current);
            bp->undo.setEnabled(true);
            bp->changed = false;
            if (then) then();
        };
        // Notes already written that the figure would take away or change: asked first (twelfth DAW test, item 155).
        bool replaces = false;
        for (const auto& tk : targets) {
            ymseq::EuclidOptions o = base;
            o.shift = tk.second;
            replaces = replaces || ymseq::euclidReplacesNotes(proj().cur().lane(tk.first), contextOf(tk.first), layers,
                                                              target, o, merge);
        }
        if (!replaces) {
            write();
            return;
        }
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Question;
        if (targets.size() > 1) {
            spec.lines = {{"Write the figure into tracks " + std::to_string(targets.front().first + 1) + " to " +
                           std::to_string(targets.back().first + 1) + "?"},
                          {merge ? "The notes on its hits will be replaced." : "The notes already written will be lost."}};
        } else {
            const std::string& n = st().trackNames[size_t(cur())];
            spec.lines = {{"Write the figure into track " + std::to_string(cur() + 1) +
                           (n.empty() ? "" : " \"" + n + "\"") + "?"},
                          {merge ? "The notes on its hits will be replaced." : "The notes already written will be lost."}};
        }
        spec.confirmButtons("Apply");
        spec.overPopups = true;  // the generator stays open
        gemui::Alert::open(desk(), std::move(spec), [write](int button, const std::string&) {
            if (button == gemui::Alert::kConfirmOk) write();
        });
        (void)mel;
    };
    b.apply.onClick = [applyThen] { applyThen(nullptr); };
    euclidSame_ = sameTrack;
    // Undo greyed as soon as the pattern is no longer as Apply left it: it would undo nothing of the box's.
    euclidRefresh_ = [bp, undoable] {
        bp->undo.setEnabled(undoable(*bp));
    };
    // OK: the figure written (unless Apply just wrote it), then the window closed; Cancel: the patterns the window
    // wrote put back as they were when it opened, the tracks it switched on off again, then the window closed.
    b.ok.onClick = [bp, applyThen, sameTrack] {
        if (!bp->changed || !sameTrack()) {
            bp->close();
            return;
        }
        applyThen([bp] { bp->close(); });
    };
    b.cancel.onClick = [this, bp] {
        if (!bp->before.empty()) {
            // One undo step per pattern written, of its state before the Cancel; then only the lanes written come back.
            std::set<int> pats;
            for (const auto& [at, lane] : bp->before) pats.insert(at.first);
            for (int idx : pats) pushUndoFor(idx);
            edit([bp](plugin::NonParamState& s) {
                for (const auto& [at, lane] : bp->before) {
                    ymseq::Pattern& p = s.seq.patterns[size_t(at.first)];
                    const ymseq::LanePtr& now = p.lanes[size_t(at.second)];
                    // Changed since (R61): unlike every state an Apply left (N1).
                    const auto w = bp->wrote.find(at);
                    const auto sameLane = [&now](const ymseq::LanePtr& e) {
                        return now == e || (now && e && *now == *e);
                    };
                    if (w == bp->wrote.end() ? !sameLane(ymseq::LanePtr{})
                                             : std::none_of(w->second.begin(), w->second.end(), sameLane))
                        continue;
                    p.lanes[size_t(at.second)] = lane;
                    p.compact();
                }
            });
            for (int t : bp->switchedOn) m_.set(plugin::paramIndex(t, plugin::Track::On), 0);
        }
        bp->before.clear();
        bp->wrote.clear();
        bp->switchedOn.clear();
        bp->afterApply.reset();
        bp->undo.setEnabled(false);
        bp->close();
    };
    // Closed (OK, Cancel, its close box, Escape, another track focused): the figure no longer plays, and Space goes
    // back to the sequencer (the box is only hidden, its Listen kept taking Space).
    b.onClose = [this, bp] {
        euclidListen_ = nullptr;
        if (!bp->listening) return;
        bp->listening = false;
        desk().cancel(bp->timer);
        bp->timer = 0;
        bp->preview.setPlay(-1);
        bp->circle.setPlay(-1);
        bp->listen.setOn(false);
        bp->listen.setIcon(&icons::kSmallPlay.bitmap());
    };

    // Layout: padding 12, two columns (the layer's figure on the left, the circle on the right), the rows of the
    // layers across, then the options in two columns and the buttons. The box opens under the Euclid button, kept on
    // the desktop.
    const double lh = lineH(16);
    // The labels' column as wide as the widest label in the interface language, 76 at least: a long
    // translation ("Probabilidad", "Scostamento") is not cut by its slider.
    double LAB = 76;
    for (const Text* t : {&b.layerLabel, &b.accentLabel, &b.lengthLabel, &b.notesLabel})
        LAB = std::max(LAB, t->naturalWidth() + 8);
    for (const Text& t : b.labels) LAB = std::max(LAB, t.naturalWidth() + 8);
    for (const Text& t : b.optLabels) LAB = std::max(LAB, t.naturalWidth() + 8);
    const double bh = b.apply.naturalHeight();
    // The row of the buttons (Merge, Fill and its note, Rhythms, Listen; Undo and Apply) widens the box when it does not
    // fit in the two columns.
    const double buttonsW = b.merge.naturalWidth() + 4 + b.fill.naturalWidth() + 4 +
                            std::max(b.fillInst.naturalWidth(), 20.0) + 12 + b.rhythms.naturalWidth() + 4 +
                            b.listen.naturalWidth() + 12 + b.undo.naturalWidth() + 6 + b.apply.naturalWidth();
    const double LW = 310, GAP = 16, RW = std::max(220.0, buttonsW - LW - GAP), EW = LW + GAP + RW;
    const double valW = b.values[0].naturalWidth(), optValW = b.optValues[0].naturalWidth();
    const double top = gemui::FloatWindow::kInset + gemui::TitleBar::kHeight + 8;
    const double boxH = top + 13 + 6 + bh + 6 + 4 * (lh + 5) + bh + 6 + bh + 10 +
                        EuclidPreview::heightFor(ymseq::kEuclidLayers) + 10 + 4 * (lh + 5) + 6 + bh + 10 + bh + 12;
    const Rect r = anchorFor_ ? anchorFor_->bounds() : euclid_.bounds();  // the Tracker's own Euclid button too
    const double x = std::max(4.0, std::min(double(r.x), double(desk().width()) - EW - 28));
    double y = std::max(4.0, std::min(double(r.bottom() + 2), double(desk().height()) - boxH - 4));
    const double x0 = x + 12, xr = x0 + LW + GAP;
    double y0 = y + top;
    b.name.setBox({x0, y0, EW, 13});
    y0 += 13 + 6;
    const double colTop = y0;
    // Left column: the layer tabs, the four sliders, Invert and Mirror, the note.
    b.layerLabel.setBox({x0, y0 + (bh - lh) / 2, LAB, lh});
    double tx = x0 + LAB;
    for (size_t i = 0; i < b.tabs.size(); ++i) {
        Button& t = b.tabs[i];
        const double w = std::max(22.0, t.naturalWidth());
        t.setBox({tx, y0, w, bh});
        tx += w + 3;
        b.layerOn[i].setBox({tx, y0 + (bh - gemui::CheckBox::kBox) / 2, double(gemui::CheckBox::kBox),
                             double(gemui::CheckBox::kBox)});
        tx += gemui::CheckBox::kBox + 8;
    }
    y0 += bh + 6;
    for (size_t i = 0; i < 4; ++i) {
        b.labels[i].setBox({x0, y0, LAB, lh});
        b.sliders[i].setBox({x0 + LAB, y0 + (lh - 16) / 2, LW - LAB - 8 - valW, 16});
        b.values[i].setBox({x0 + LW - valW, y0, valW, lh});
        y0 += lh + 5;
    }
    b.invert.setBox({x0 + LAB, y0, b.invert.naturalWidth(), bh});
    b.mirror.setBox({x0 + LAB + b.invert.naturalWidth() + 8, y0, b.mirror.naturalWidth(), bh});
    y0 += bh + 6;
    b.target.setBox({x0, y0 + (bh - lh) / 2, LAB, lh});
    b.inst.setBox({x0 + LAB, y0, std::max(b.inst.naturalWidth(), 20.0), bh});
    y0 += bh + 10;
    // Right column: the circle.
    const double cs = std::min(RW, y0 - 10 - colTop);
    b.circle.setBox({xr + (RW - cs) / 2, colTop, cs, cs});
    // The rows of the layers, across.
    const double ph = EuclidPreview::heightFor(ymseq::kEuclidLayers);
    b.preview.setBox({x0, y0, EW, ph});
    y0 += ph + 10;
    // Options: Chance, Velocity, Swing, Notes on the left; Accent, Length, Tracks, Offset on the right.
    const double oy = y0;
    for (size_t i = 0; i < 3; ++i) {
        b.optLabels[i].setBox({x0, y0, LAB, lh});
        b.optSliders[i].setBox({x0 + LAB, y0 + (lh - 16) / 2, LW - LAB - 8 - optValW, 16});
        b.optValues[i].setBox({x0 + LW - optValW, y0, optValW, lh});
        y0 += lh + 5;
    }
    b.notesLabel.setBox({x0, y0, LAB, lh});
    const double chW = b.chord.naturalWidth();
    b.notes.setBox({x0 + LAB, y0, LW - LAB - 8 - chW, lh});
    b.chord.setBox({x0 + LW - chW, y0 + (lh - bh) / 2, chW, bh});
    y0 = oy;
    b.accentLabel.setBox({xr, y0, LAB, lh});
    b.accentBtn.setBox({xr + LAB, y0 + (lh - bh) / 2, b.accentBtn.naturalWidth(), bh});
    y0 += lh + 5;
    b.lengthLabel.setBox({xr, y0, LAB, lh});
    b.lengthBtn.setBox({xr + LAB, y0 + (lh - bh) / 2, b.lengthBtn.naturalWidth(), bh});
    y0 += lh + 5;
    for (size_t i = 3; i < 5; ++i) {
        b.optLabels[i].setBox({xr, y0, LAB, lh});
        b.optSliders[i].setBox({xr + LAB, y0 + (lh - 16) / 2, RW - LAB - 8 - valW, 16});
        b.optValues[i].setBox({xr + RW - valW, y0, valW, lh});
        y0 += lh + 5;
    }
    y0 = oy + 4 * (lh + 5) + 6;
    // Buttons: Merge, Fill and its note, Rhythms, Listen on the left; Undo and Apply on the right.
    double bx = x0;
    for (Button* btn : {&b.merge, &b.fill}) {
        btn->setBox({bx, y0, btn->naturalWidth(), bh});
        bx += btn->naturalWidth() + 4;
    }
    b.fillInst.setBox({bx, y0, std::max(b.fillInst.naturalWidth(), 20.0), bh});
    bx += std::max(b.fillInst.naturalWidth(), 20.0) + 12;
    for (Button* btn : {&b.rhythms, &b.listen}) {
        btn->setBox({bx, y0, btn->naturalWidth(), bh});
        bx += btn->naturalWidth() + 4;
    }
    b.apply.setBox({x0 + EW - b.apply.naturalWidth(), y0, b.apply.naturalWidth(), bh});
    b.undo.setBox({x0 + EW - b.apply.naturalWidth() - 6 - b.undo.naturalWidth(), y0, b.undo.naturalWidth(), bh});
    y0 += bh + 10;
    // Cancel and OK centred under the buttons, as in the Polymetry window.
    const double cw = b.cancel.naturalWidth(), okw = b.ok.naturalWidth();
    const double cx = std::round(x0 + (EW - cw - 16 - okw) / 2);
    b.cancel.setBox({cx, y0, cw, bh});
    b.ok.setBox({cx + cw + 16, y0, okw, bh});
    y0 += bh;
    instLabel();
    setLabels();
    b.changed = true;
    euclidWin_ = std::move(boxPtr);
    m_.add(*euclidWin_);
    b.place({x, y, EW + 24, y0 + 12 - y});
    b.open();
}

// A project replaced: what these windows would put back belongs to the project before; none of it is applied.
void SeqWindow::projectReplaced() {
    if (euclidWin_) {
        if (auto* b = dynamic_cast<EuclidBox*>(euclidWin_.get())) {
            b->before.clear();
            b->wrote.clear();
            b->switchedOn.clear();
            b->afterApply.reset();
            b->applyStep.reset();
        }
        euclidWin_->close();  // Listen stopped (its onClose)
        euclidWin_.reset();   // the next opening starts from the new project
    }
    euclidListen_ = nullptr;
    m_.poly_.forget();
    m_.stepWin_.forget();
    // The effects windows of a cell take a new snapshot when they open again (FxWindow::openStep).
    for (bool master : {false, true})
        if (m_.stepFxWindow(master).isOpen()) m_.stepFxWindow(master).close();
}

}  // namespace stym::pluginui
