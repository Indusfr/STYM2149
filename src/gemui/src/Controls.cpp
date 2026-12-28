// STYM2149 — gemui: GEM controls
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "gemui/Controls.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "gemui/Desktop.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Look.h"

// The basic controls of Controls.h: their painting in the ST look (and the prototype's and Falcon looks), their mouse
// and keyboard handling, and the locale-proof decimal helpers. Each class keeps its CSS reference in the header.

namespace stym::gemui {
namespace {

// Indices in the glyph tables (FontData.h: U+E001 is index 95).
constexpr int kGlyphClose = 99;  // E005: close box
constexpr int kGlyphSize = 100;  // E006: size box
constexpr int kGlyphFull = 101;  // E007: full-screen box

bool isDigit(char32_t c) noexcept { return c >= '0' && c <= '9'; }

// A glyph of the 8×8 font at twice its size, each pixel a 2×2 square, its ink centred in a: the close and
// full-screen boxes of a title bar, twice as big (Indus, 24/10/2026 20:40) and square like those of the ST's
// desktop in low resolution, where the AES draws them from the 8×8 font (25/10/2026 16:28); the 8×16 glyphs
// are 7 × 11.
void doubledGlyph(Painter& p, int index, const Rect& a, Color c) {
    const Font::Raster g = Font::raster(8, index, 0, Face::kSystem);
    int r0 = g.count, r1 = -1;
    uint16_t cols = 0;
    for (int r = 0; r < g.count; ++r)
        if (const uint16_t bits = g.bits(r)) {
            r0 = std::min(r0, r);
            r1 = r;
            cols |= bits;
        }
    if (r1 < 0) return;
    const int c0 = std::countl_zero(cols), c1 = 15 - std::countr_zero(cols);
    const int x = a.x + (a.w - 2 * (c1 - c0 + 1)) / 2, y = a.y + (a.h - 2 * (r1 - r0 + 1)) / 2;
    for (int r = r0; r <= r1; ++r)
        for (int k = c0; k <= c1; ++k)
            if (g.bits(r) & (0x8000 >> k)) p.fill({x + 2 * (k - c0), y + 2 * (r - r0), 2, 2}, c);
}

// First number of a text (the prototype's `-?[0-9]+([.,][0-9]+)?`), comma included.
std::string firstNumber(const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i) {
        size_t j = i;
        if (s[j] == '-') ++j;
        if (j >= s.size() || !isDigit(char32_t(s[j]))) continue;
        while (j < s.size() && isDigit(char32_t(s[j]))) ++j;
        if (j + 1 < s.size() && (s[j] == '.' || s[j] == ',') && isDigit(char32_t(s[j + 1]))) {
            ++j;
            while (j < s.size() && isDigit(char32_t(s[j]))) ++j;
        }
        return s.substr(i, j - i);
    }
    return {};
}

}  // namespace

std::optional<double> typedNumber(std::string_view text) {
    const std::string n = firstNumber(std::string(text));
    if (n.empty()) return std::nullopt;
    const double v = readDecimal(n);
    if (!std::isfinite(v)) return std::nullopt;
    return v;
}

namespace {

// The last character of a UTF-8 text taken off, whole.
void popUtf8(std::string& s) {
    while (!s.empty() && (uint8_t(s.back()) & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}

// The locale's decimal separator, whole: a few locales have one of several bytes.
std::string localePoint() {
    const std::lconv* lc = std::localeconv();
    return lc && lc->decimal_point && lc->decimal_point[0] ? std::string(lc->decimal_point) : std::string(".");
}

}  // namespace

double readDecimal(std::string_view text, size_t* used) {
    // '.' and ',' read as the locale's separator; `from` gives each byte of t its place in text, for `used`.
    const std::string point = localePoint();
    std::string t;
    std::vector<size_t> from;
    t.reserve(text.size() + 4);
    for (size_t i = 0; i < text.size(); ++i) {
        const bool sep = text[i] == '.' || text[i] == ',';
        const std::string_view put = sep ? std::string_view(point) : text.substr(i, 1);
        t += put;
        from.insert(from.end(), put.size(), i);
    }
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (used) {
        const size_t at = size_t(end - t.c_str());
        *used = at < from.size() ? from[at] : text.size();
    }
    return v;
}

std::string formatDecimal(const char* format, double v) {
    char b[64];
    std::snprintf(b, sizeof b, format, v);
    std::string out = b;
    const std::string point = localePoint();
    if (point != ".")
        for (size_t at = out.find(point); at != std::string::npos; at = out.find(point, at + 1))
            out.replace(at, point.size(), ".");
    return out;
}

// ------------------------------------------------------------------------------------------------- Label

void Label::setText(std::string t) {
    if (t == text_) return;
    text_ = std::move(t);
    repaint();
}

void Label::setPx(int px) {
    if (px == px_) return;
    px_ = px;
    repaint();
}

void Label::setFace(Face f) {
    if (f == face_) return;
    face_ = f;
    repaint();
}

void Label::setColor(Color c) {
    if (c == color_) return;
    color_ = c;
    repaint();
}

void Label::setAlign(Align a) {
    align_ = a;
    repaint();
}

void Label::setDim(bool dim) {
    if (dim == dim_) return;
    dim_ = dim;
    repaint();
}

void Label::setOpacity(double a) {
    if (a == opacity_) return;
    opacity_ = a;
    repaint();
}

void Label::setRaw(bool raw) {
    if (raw == raw_) return;
    raw_ = raw;
    repaint();
}

double Label::naturalWidth() const noexcept {
    const RawText raw(raw_);
    return Font::width(text_, px_, 0, face_);
}

double Label::opacity() const noexcept { return dim_ ? opacity_ * kOpacityLabelOff : opacity_; }

// The text starts from the box's fractional position (as in the browser) and is centred vertically on a line of px.
void Label::paint(Painter& p) {
    const RawText raw(raw_);
    const Box& b = box();
    double x = b.x;
    if (align_ == Align::Center) x = b.x + (b.w - naturalWidth()) / 2;
    else if (align_ == Align::Right) x = b.x + b.w - naturalWidth();
    const double top = b.y + (b.h - px_) / 2;
    // Dim: grey in the prototype; in the GEM look, its own colour dotted by the label's opacity group.
    p.text(text_, x, top, px_, dim_ && prototypeLook() ? colors::kGreyDisabled : color_, 0, face_);
}

// ------------------------------------------------------------------------------------------------ CheckBox

void CheckBox::setText(std::string t) {
    if (t == text_) return;
    text_ = std::move(t);
    repaint();
}

void CheckBox::setChecked(bool c) {
    if (c == checked_) return;
    checked_ = c;
    repaint();
}

double CheckBox::naturalWidth() const noexcept {
    return text_.empty() ? double(kBox) : kBox + kGap + Font::width(text_, 16);
}

void CheckBox::click() {
    if (!enabled()) return;
    setChecked(!checked_);
    if (onChange) onChange(checked_);
}

void CheckBox::mouseDown(const MouseEvent& e) {
    if (e.button == MouseButton::Left) click();
}

void CheckBox::paintSquare(Painter& p, const Rect& sq, bool on, Color ink) {
    // The colour look (Indus, 15/11/2026 16:16): a square grey button in a black outline, raised while
    // unchecked (light at the top left, shade at the bottom right), pushed in and crossed while checked.
    const bool falcon = falconLook();
    if (falcon) {
        p.fill(sq, on ? colors::kFaceDown : colors::kFace);
        p.frame(sq, 1, ink);
        relief(p, sq.inset(1), !on, 1);
    } else {
        p.fill(sq, colors::kPaper);
        p.frame(sq, 1, ink);
    }
    if (!on) return;
    // Colour look: the cross sits 1 px up and left of the pushed-in centre (Indus, 15/11/2026 16:38).
    const int in = falcon ? 2 : 1;
    const int shift = falcon ? 1 : 0;
    const int x0 = sq.x + in - shift, y0 = sq.y + in - shift, n = sq.w - in - 1;
    for (int i = 0; i < n; ++i) {
        p.pixel(x0 + i, y0 + i, ink);
        p.pixel(x0 + n - 1 - i, y0 + i, ink);
    }
}

void CheckBox::paint(Painter& p) {
    const Rect r = bounds();
    const Rect sq{r.x, r.y + (r.h - kBox) / 2, kBox, kBox};
    const Color ink = enabled() ? colors::kBlack : colors::kGreyDisabled;
    paintSquare(p, sq, checked_, ink);
    if (!text_.empty()) p.textAt(text_, r.x + kBox + kGap, snap(r.y + (r.h - 16) / 2.0 + Font::ascent(16)), 16, ink);
}

// ------------------------------------------------------------------------------------------------ Button

void Button::setText(std::string t) {
    if (t == text_) return;
    text_ = std::move(t);
    repaint();
}

void Button::setStyle(Style s) {
    style_ = s;
    repaint();
}

void Button::setPx(int px) {
    px_ = px;
    repaint();
}

void Button::setFace(Face f) {
    if (f == face_) return;
    face_ = f;
    repaint();
}

void Button::setOn(bool on) {
    if (on == on_) return;
    on_ = on;
    repaint();
}

void Button::setSelected(bool sel) {
    if (sel == sel_) return;
    sel_ = sel;
    repaint();
}

void Button::setIcon(const Bitmap* icon) {
    // Nothing to repaint, as setText and setOn. Every caller hands over the address of a static bitmap
    // (icons::k...), so the same address is the same picture; a bitmap built again under the same address would need
    // repaint() (C-9).
    if (icon == icon_) return;
    icon_ = icon;
    repaint();
}

void Button::setPending(bool p) {
    if (p == pending_) return;
    pending_ = p;
    repaint();
}

void Button::setExit(bool e) {
    if (e == exit_) return;
    exit_ = e;
    repaint();
}

// The shadow overhangs the box by 2 px to the right and below, in the GEM look only.
void Button::setCheckLook(bool c) {
    if (c == check_) return;
    check_ = c;
    repaint();
}

void Button::setRadioLook(bool r) {
    if (r == radio_) return;
    radio_ = r;
    repaint();
}

void Button::setPopup(bool p) {
    if (p == popup_) return;
    popup_ = p;
    setOverhang(p && !prototypeLook() ? kGemShadow : 0);
    repaint();
}

double Button::opacity() const noexcept {
    if (!prototypeLook()) return 1.0;
    return enabled() && !greyed_ && !lookOff_ ? 1.0 : offOpacity_;
}

void Button::setCrossed(bool c) {
    if (c == crossed_) return;
    crossed_ = c;
    repaint();
}

void Button::setMarked(bool m) {
    if (m == marked_) return;
    marked_ = m;
    repaint();
}

void Button::setGreyed(bool g) {
    if (g == greyed_) return;
    greyed_ = g;
    if (g) pressed_ = false;
    repaint();
}

void Button::setLookOff(bool off) {
    if (off == lookOff_) return;
    lookOff_ = off;
    repaint();
}

void Button::setPadding(int padY, int padX) {
    padY_ = padY;
    padX_ = padX;
    repaint();
}

void Button::setMinWidth(double w) {
    minWidth_ = w;
    repaint();
}

// Border and padding of the classes quoted at the top of the class (.btn, .dflt, .chtabs .btn), unless setPadding
// set others.
int Button::border() const noexcept { return style_ == Style::Default ? 4 : 2; }
// GEM borders, measured on Devpac 3: 1 px for a button, 2 px for an EXIT one (Cancel), 3 px for the default.
// Indus, 01/11/2026 22:10: 2 px for every button, pop-up buttons included; the default one keeps its 3 px.
// Indus, 24/12/2026: the default 4 px, in the Color look and in monochrome, so that it shows.
int Button::drawnBorder() const noexcept {
    if (prototypeLook()) return border();
    return style_ == Style::Default ? 4 : 2;  // the default 4 px in both looks (Indus, 24/12/2026 02:39)
}
int Button::padX() const noexcept {
    const int base = padX_ >= 0 ? padX_ : style_ == Style::Default ? 8 : style_ == Style::Tab ? 7 : 10;
    return padCut_ > 0 ? std::max(std::min(base, 2), base - padCut_) : base;
}

void Button::setPadCut(int cut) {
    if (cut == padCut_) return;
    padCut_ = cut;
    repaint();
}
int Button::padY() const noexcept {
    if (padY_ >= 0) return padY_;
    return style_ == Style::Default ? 1 : style_ == Style::Tab ? 2 : 3;
}

void Button::setTint(bool on, Color c) {
    if (tinted_ == on && (!on || tint_ == c)) return;
    tinted_ = on;
    tint_ = c;
    repaint();
}

void Button::setRaw(bool raw) {
    if (raw == raw_) return;
    raw_ = raw;
    repaint();
}

void Button::setElide(bool on) {
    if (on == elide_) return;
    elide_ = on;
    repaint();
}

void Button::setDimPart(size_t from, size_t to) {
    if (from >= to) from = to = 0;
    if (from == dimFrom_ && to == dimTo_) return;
    dimFrom_ = from;
    dimTo_ = to;
    repaint();
}

std::string Button::tipAt(Point p) const {
    std::string tip = Widget::tipAt(p);
    // A name as the system gives it (a port's, a controller file's): an interface text cut shows whole in its menu.
    if (!elide_ || !raw_ || icon_ || contentWidth(text_) <= bounds().w - 2 * (border() + padX())) return tip;
    return tip.empty() ? text_ : text_ + "\n" + tip;
}

// Text, then the icon after an 8 px gap (no gap without text).
double Button::contentWidth(std::string_view text) const noexcept {
    const RawText raw(raw_);
    double w = Font::width(text, px_, 0, face_);
    if (icon_) w += (text.empty() ? 0 : 8) + icon_->w;
    return w;
}

double Button::naturalWidth() const noexcept { return widthFor(text_); }
double Button::widthFor(std::string_view text) const noexcept {
    if (check_) return CheckBox::kBox;
    if (radio_) return kRadio + kRadioGap + Font::width(text, px_, 0, face_) + 2;
    return std::max(minWidth_, contentWidth(text) + 2 * (border() + padX()));
}

// Height of the line: that of the text, or of the icon if it is taller; a button without text only has its icon (the
// prototype's svg in display:block: 11 px in .tbar). A glyph outside the font ("♪" of a Song block) enlarges the
// line to the measurements of the fallback font, as in the browser (26 px instead of 24 for a 14 px button).
int Button::lineHeight() const noexcept {
    if (text_.empty() && icon_) return icon_->h;
    return std::max(px_ + fallbackGrowth().height(), icon_ ? icon_->h : 0);
}

Font::LineBox Button::fallbackGrowth() const noexcept {
    const RawText raw(raw_);
    const Font::LineBox lb = Font::lineBox(text_, px_), nb = Font::lineBox({}, px_);
    return {lb.ascent - nb.ascent, lb.descent - nb.descent};
}

int Button::naturalHeight() const noexcept {
    const int line = lineHeight();
    const int bottom = style_ == Style::Tab && sel_ ? 4 : border();
    return line + 2 * padY() + border() + bottom;
}

// Steps: check-box look, face (Falcon relief or plain), border and pop-up shadow, tab rule, pending dashes, content
// (text then icon, dotted when disabled in the GEM look), then the marks drawn over it (marked square, cross).
void Button::paint(Painter& p) {
    const RawText raw(raw_);
    const Rect r = bounds();
    const bool gem = !prototypeLook();
    // Reverse video while on, or while pressed (until the release, wherever the pointer is).
    const bool inverse = on_ || pressed_;
    const bool off = !enabled() || greyed_ || lookOff_;
    if (check_) {  // GEM's check box, dotted while disabled
        const int k = CheckBox::kBox;
        const Rect sq{r.x, r.y + (r.h - k) / 2, k, k};
        CheckBox::paintSquare(p, sq, on_, off ? colors::kGreyDisabled : colors::kBlack);
        return;
    }
    if (radio_) {
        //TOS 4's radio button: a black ring; inside, in the Color look, a grey face whose 1 px edge is lit at
        // the top left and shaded at the bottom right (the reverse while on, sunken); white in monochrome. A black dot
        // while on or pressed.
        const int d = kRadio;
        const int ox = r.x, oy = r.y + (r.h - d) / 2;
        const double c = (d - 1) / 2.0, rad = d / 2.0;
        const bool color = falconLook(), sel = on_ || pressed_;
        for (int j = 0; j < d; ++j)
            for (int i = 0; i < d; ++i) {
                const double dx = i - c, dy = j - c, dist = std::sqrt(dx * dx + dy * dy);
                if (dist >= rad) continue;
                Color k;
                if (dist >= rad - 1.2) k = colors::kBlack;
                else if (!color) k = colors::kPaper;
                else if (dist >= rad - 2.3) k = ((dx + dy < 0) != sel) ? colors::kPaper : colors::kShadow;
                else k = colors::kFace;
                if (sel && dist < rad - 4.2) k = colors::kBlack;
                p.pixel(ox + i, oy + j, k);
            }
        const int line = lineHeight();
        const Color ink = off ? colors::kGreyDisabled : colors::kBlack;
        p.text(text_, r.x + d + kRadioGap, r.y + (r.h - line) / 2.0 + (line - px_) / 2.0, px_, ink, 0, face_);
        return;
    }
    // Disabled: the browser's grey text in the prototype; in the GEM look, black text dotted below.
    const Color ink = inverse ? (falconLook() ? colors::kPaper : colors::kWhite)  // white in both looks
                      : off && !classOff_ && !gem    ? colors::kButtonTextOff
                                                     : colors::kBlack;
    // The Falcon look: a grey face in relief, a black outline, 2 px for an exit or default button.
    const bool falcon = falconLook();  // the prototype's look too: the main window
    if (falcon) {
        // TOS 4.04 (Indus's captures, 15/11/2026 15:08): selected, a flat dark grey face and white text; otherwise
        // a 1 px white light at the top left and a grey shade at the bottom right inside the black outline.
        // A pop-up button: a white field in a 1 px black frame with its black shadow, as TOS 4's.
        if (popup_ && !inverse) {
            p.fill(r, colors::kPaper);
            p.frame(r, 1, colors::kBlack);
        } else {
            p.fill(r, inverse ? colors::kFaceDown : tinted_ ? tint_ : colors::kFace);
            // The default button 4 px, twice an exit button's 2 px, so that it shows (Indus, 23/12/2026 17:24:
            // « en color, le cadre est de la même épaisseur, défaut ou pas »; 24/12/2026 02:31, variant A, the
            // closest to the original GEM).
            const int ow = drawnBorder();
            p.frame(r, ow, colors::kBlack);
            if (!inverse) relief(p, r.inset(ow), true, 1);
            else {
                // Pressed, as TOS 4.0x draws it (Indus, 16/11/2026 08:16): inside the outline, a black shade at the
                // top left and the face's light grey at the bottom right.
                const Rect in = r.inset(ow);
                if (tinted_) p.fill({in.x, in.bottom() - 3, in.w, 3}, tint_);
                pressedRelief(p, in);
            }
        }
    } else {
        p.fill(r, inverse ? colors::kBlack : colors::kWhite);
    }
    // The layout keeps the prototype's border (bw); the GEM look draws its own inside the same box.
    const int bw = border();
    if (!falcon) p.frame(r, drawnBorder(), colors::kBlack);
    if ((gem || falcon) && popup_) {
        // GEM shadow (Devpac 3's pop-up buttons): 2 px to the right from one pixel below the top, 2 px below from one
        // pixel right of the left edge.
        p.fill({r.right(), r.y + 1, kGemShadow, r.h + 1}, colors::kBlack);
        p.fill({r.x + 1, r.bottom(), r.w + 1, kGemShadow}, colors::kBlack);
    }
    int bottom = bw;
    if (style_ == Style::Tab && sel_) {
        bottom = 4;
        const Rect rule{r.x, r.bottom() - 4, r.w, 4};
        if (falconLook() || prototypeLook()) {
            p.fill(rule, colors::kGreen);
        } else {
            // Monochrome (Indus, 02/12/2026 05:06): a 50 % checkerboard rule, anchored on the button (a
            // window moved by a copy of its pixels keeps the same weave).
            Tile weft;
            weft.w = weft.h = 2;
            weft.px[0] = weft.px[3] = colors::kBlack;
            weft.px[1] = weft.px[2] = colors::kWhite;
            p.tile(rule, weft, {r.x, r.y});
        }
    }
    if (pending_ && !falconLook() && !prototypeLook()) {
        // Monochrome (Indus, 02/12/2026, choice C for the patch selected): a solid white frame edged in black.
        // (black on both sides: the face's own black on an inverse button, a rule on a white one).
        p.frame(r, 1, colors::kBlack);
        p.frame(r.inset(1), 2, colors::kWhite);
        p.frame(r.inset(3), 1, colors::kBlack);
    } else if (pending_) {
        // outline: 2px dashed green, offset -2 px (on the border): 6 px dashes.
        // Every 12 px from the top-left corner along each side: a 6 px dash, then a 6 px gap.
        for (int x = r.x; x < r.right(); x += 12) {
            p.fill({x, r.y, std::min(6, r.right() - x), 2}, colors::kGreen);
            p.fill({x, r.bottom() - 2, std::min(6, r.right() - x), 2}, colors::kGreen);
        }
        for (int y = r.y; y < r.bottom(); y += 12) {
            p.fill({r.x, y, 2, std::min(6, r.bottom() - y)}, colors::kGreen);
            p.fill({r.right() - 2, y, 2, std::min(6, r.bottom() - y)}, colors::kGreen);
        }
    }
    // Content centred in the inner box (like a <button> larger than its text).
    const Box& b = box();
    const int line = lineHeight();
    const double inner = b.h - bw - bottom - 2 * padY();
    const double lineTop = b.y + bw + padY() + (inner - line) / 2;
    // Too wide for the box: the text in the interface language, cut at a character and ended with "...",
    // drawn as it is.
    std::string shown;
    bool cut = false;
    if (elide_ && !icon_) {
        const double room = b.w - 2 * (border() + padX());
        if (contentWidth(text_) > room) {
            const std::string full = raw_ ? text_ : std::string(uiText(text_));
            const RawText as(true);
            std::vector<size_t> ends;  // the end of each character
            for (size_t pos = 0; pos < full.size();) {
                nextCodepoint(full, pos);
                ends.push_back(pos);
            }
            shown = "...";
            for (size_t n = ends.size(); n-- > 0;) {
                std::string t = full.substr(0, ends[n]);
                while (!t.empty() && t.back() == ' ') t.pop_back();
                t += "...";
                if (Font::width(t, px_, 0, face_) <= room) {
                    shown = std::move(t);
                    break;
                }
            }
            cut = true;
        }
    }
    const RawText cutRaw(cut);
    const std::string_view drawn = cut ? std::string_view(shown) : std::string_view(text_);
    const double x = b.x + (b.w - (cut ? Font::width(drawn, px_, 0, face_) : contentWidth(text_))) / 2;
    // Fallback glyph: the line grows to its measurements and the baseline moves down with its ascent (Painter::text
    // places it below the whole line box).
    const bool dotted = gem && off;
    if (dotted) p.beginOpacity(r.inset(drawnBorder()), offOpacity_);  // a GEM grey whatever the opacity
    const double ty = lineTop + (line - px_ - fallbackGrowth().height()) / 2.0;
    if (dimTo_ > dimFrom_ && !cut && !dotted && raw_ && dimTo_ <= text_.size()) {
        // A part grey: the text before it, the part as a disabled button's, the rest.
        const std::string_view all(text_), a = all.substr(0, dimFrom_), m = all.substr(dimFrom_, dimTo_ - dimFrom_),
                               z = all.substr(dimTo_);
        const RawText as(true);
        const double mx = x + Font::width(a, px_, 0, face_), zx = mx + Font::width(m, px_, 0, face_);
        p.text(a, x, ty, px_, ink, 0, face_);
        p.beginOpacity(Rect{int(std::floor(mx)), r.y, int(std::ceil(zx - mx)) + 1, r.h}.intersect(r.inset(drawnBorder())),
                       offOpacity_);
        p.text(m, mx, ty, px_, ink, 0, face_);
        p.endOpacity();
        p.text(z, zx, ty, px_, ink, 0, face_);
    } else {
        p.text(drawn, x, ty, px_, ink, 0, face_);
    }
    if (icon_) {
        const double ix = x + Font::width(text_, px_, 0, face_) + (text_.empty() ? 0 : 8);
        const Color iconInk = iconColor_ && falconLook() && !dotted ? iconColor_ : ink;
        p.bitmap(*icon_, snap(ix), snap(lineTop + (line - icon_->h) / 2.0), iconInk);
    }
    if (dotted) p.endOpacity();
    if (marked_) {
        // 1 px inside the drawn border, from the top right corner.
        const int db = drawnBorder();
        p.fill({r.right() - db - 1 - 4, r.y + db + 1, 4, 4}, ink);
    }
    if (crossed_) {
        // One pixel per step along each diagonal of the inner box, over the text.
        const int db = drawnBorder(), below = style_ == Style::Tab && sel_ ? 4 : db;
        const int x0 = r.x + db, y0 = r.y + db, w = r.w - 2 * db, h = r.h - db - below;
        const int n = std::max(w, h);
        for (int i = 0; i < n; ++i) {
            const int dx = n > 1 ? i * (w - 1) / (n - 1) : 0, dy = n > 1 ? i * (h - 1) / (n - 1) : 0;
            p.pixel(x0 + dx, y0 + dy, ink);
            p.pixel(x0 + w - 1 - dx, y0 + dy, ink);
        }
    }
}

// Right click: onContext at once. Left press: reverse video until the release, which clicks only over the button.
void Button::mouseDown(const MouseEvent& e) {
    if (e.button == MouseButton::Right) {
        if (onContext) onContext(e.pos);
        return;
    }
    if (e.button != MouseButton::Left || greyed_) return;
    pressed_ = true;
    downAt_ = e.pos;
    dragging_ = false;
    repaint();
}

void Button::mouseDrag(const MouseEvent& e) {
    if (!pressed_ || !onDragDrop) return;
    if (!dragging_ && std::abs(e.pos.x - downAt_.x) < 4 && std::abs(e.pos.y - downAt_.y) < 4) return;
    dragging_ = true;
    if (onDragMove) onDragMove(e.pos);
}

void Button::click() {
    if (!enabled() || greyed_ || !onClick) return;
    const std::function<void()> f = onClick;  // the action may destroy the button
    f();
}

void Button::mouseUp(const MouseEvent& e) {
    if (!pressed_) return;
    pressed_ = false;
    repaint();
    if (dragging_) {  // a drag (onDragDrop): no click
        dragging_ = false;
        const std::function<void(Point)> drop = onDragDrop;
        const std::function<void()> end = onDragEnd;
        if (drop) drop(e.pos);
        if (end) end();
        return;
    }
    // Copy: the action may destroy the button (button of an alert box).
    if (bounds().contains(e.pos) && onClick) {
        const std::function<void()> f = onClick;
        f();
    }
}

void Button::mouseDoubleClick(const MouseEvent& e) {
    if (!enabled() || !bounds().contains(e.pos) || !onDoubleClick) return;
    dblMods_ = e.mods;
    const std::function<void()> f = onDoubleClick;
    f();
}

void Button::mouseCancel() {
    if (!pressed_) return;
    pressed_ = false;
    repaint();
    if (dragging_) {
        dragging_ = false;
        if (onDragEnd) onDragEnd();
    }
}

// ------------------------------------------------------------------------------------------------- Arrows

namespace {

// Glyphs of the prototype's ::-webkit-scrollbar-button (8 × 10 SVG, one rectangle per segment), by the way they
// point: those of its horizontal buttons point inwards (decrement: right, increment: left).
// Ten rows of one byte, bit 7 = column 0 (Bitmap); indexed by Arrow.
constexpr uint8_t kArrowGlyphs[4][10] = {
    {0x18, 0x3C, 0x66, 0xC3, 0x81, 0xE7, 0x24, 0x24, 0x24, 0x3C},  // up
    {0x3C, 0x24, 0x24, 0x24, 0xE7, 0x81, 0xC3, 0x66, 0x3C, 0x18},  // down
    {0x0C, 0x1C, 0x34, 0x67, 0xC1, 0xC1, 0x67, 0x34, 0x1C, 0x0C},  // left
    {0x30, 0x38, 0x2C, 0xE6, 0x83, 0x83, 0xE6, 0x2C, 0x38, 0x30},  // right
};
constexpr int kArrowRule = 2;

}  // namespace

void paintArrowCell(Painter& p, const Rect& r, Arrow arrow, ArrowRules rules) {
    if (r.empty()) return;
    p.fill(r, colors::kWhite);
    if (rules.top) p.fill({r.x, r.y, r.w, kArrowRule}, colors::kBlack);
    if (rules.left) p.fill({r.x, r.y, kArrowRule, r.h}, colors::kBlack);
    if (rules.bottom) p.fill({r.x, r.bottom() - kArrowRule, r.w, kArrowRule}, colors::kBlack);
    if (rules.right) p.fill({r.right() - kArrowRule, r.y, kArrowRule, r.h}, colors::kBlack);
    if (falconLook())  // in relief inside its rules
        relief(p, {r.x + (rules.left ? kArrowRule : 0), r.y + (rules.top ? kArrowRule : 0),
                   r.w - (rules.left ? kArrowRule : 0) - (rules.right ? kArrowRule : 0),
                   r.h - (rules.top ? kArrowRule : 0) - (rules.bottom ? kArrowRule : 0)},
               true, 1);
    // Centred inside the rules (24 × 22 in a vertical scroll bar's cell, 22 × 24 in a horizontal one's).
    const int x0 = r.x + (rules.left ? kArrowRule : 0), x1 = r.right() - (rules.right ? kArrowRule : 0);
    const int y0 = r.y + (rules.top ? kArrowRule : 0), y1 = r.bottom() - (rules.bottom ? kArrowRule : 0);
    p.bitmap({8, 10, kArrowGlyphs[int(arrow)]}, x0 + (x1 - x0 - 8) / 2, y0 + (y1 - y0 - 10) / 2, colors::kBlack);
}

// ------------------------------------------------------------------------------------------------ Slider

Slider::~Slider() {
    if (Desktop* d = desktop()) {
        d->cancel(repeat_);
        d->cancel(wheelEnd_);
    }
    // A turn of the wheel just before (review): its gesture closed, as the host and the undo expect.
    if (wheeling_ && onGestureEnd) onGestureEnd();
}

void Slider::setArrows(bool on) {
    arrows_ = on;
    repaint();
}

Rect Slider::arrowRect(bool right) const noexcept {
    if (!arrows()) return {};
    const Rect r = bounds();
    return {right ? r.right() - kArrow : r.x, r.y, kArrow, r.h};
}

// With arrows, the thumb runs between the arrow cells' inner rules, kArrowInset (14 px) from each end: the 16 px cell
// and the track share that 2 px rule.
double Slider::trackStart() const noexcept {
    if (vertical_) return box().y;
    return box().x + (arrows() ? kArrowInset : 0);
}

double Slider::trackLength() const noexcept {
    if (vertical_) return box().h;
    return box().w - (arrows() ? 2 * kArrowInset : 0);
}

void Slider::setRange(double min, double max, double step) {
    const double was[] = {min_, max_, step_, value_};
    min_ = min;
    max_ = std::max(min, max);
    step_ = step;
    value_ = clampStep(value_);
    // Nothing to repaint when nothing changed (the Tracker sets its bars' ranges at each refresh).
    if (was[0] == min_ && was[1] == max_ && was[2] == step_ && was[3] == value_) return;
    repaint();
}

double Slider::clampStep(double v) const noexcept {
    // The negated test also sends NaN to the minimum. Rounding to a step can land past max: one step back then.
    if (!(v >= min_)) v = min_;
    if (v > max_) v = max_;
    if (step_ > 0) {
        v = min_ + std::round((v - min_) / step_) * step_;
        if (v > max_) v -= step_;
    }
    return v;
}

void Slider::setValue(double v) {
    v = clampStep(v);
    if (v == value_) return;
    value_ = v;
    repaint();
}

void Slider::input(double v) {
    setValue(v);
    if (onChange) onChange(value_);
}

void Slider::setVertical(bool v) {
    vertical_ = v;
    repaint();
}

void Slider::setProportional(bool on) {
    proportional_ = on;
    repaint();
}

int Slider::thumbLength() const noexcept {
    if (!proportional_ || !(step_ > 0)) return kThumb;
    const double values = std::floor((max_ - min_) / step_ + 0.5) + 1;
    return std::max(kThumb, snap(trackLength() / values));
}

// The thumb's run is the track minus the thumb; a vertical slider has its minimum at the bottom.
int Slider::thumbPos() const noexcept {
    const double ratio = max_ > min_ ? (value_ - min_) / (max_ - min_) : 0;
    return snap(trackStart() + (trackLength() - thumbLength()) * (vertical_ ? 1 - ratio : ratio));
}

Rect Slider::thumbRect() const noexcept {
    const Rect r = bounds();
    const int len = thumbLength();
    // As wide (or as tall) as a wider fader, on both axes (C-10): a horizontal slider thicker than
    // kThumb kept a thumb of kThumb and showed its track above and below it.
    return vertical_ ? Rect{r.x, thumbPos(), std::max(int(kThumb), r.w), len}
                     : Rect{thumbPos(), r.y, len, std::max(int(kThumb), r.h)};
}

void Slider::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    // Vertical: the track of length L rotated by -90° around its centre; pixel u of its length falls on row L - 1 - u,
    // hence the dots at (1, L - 2) and (3, L) modulo 4.
    const int shift = vertical_ ? ((r.h - 3) % 4 + 4) % 4 : 0;
    p.tile(r, tiles::sliderDots(), {r.x, r.y + shift});
    p.frame(r, 2, colors::kBlack);
    if (arrows()) {
        paintArrowCell(p, arrowRect(false), Arrow::Left);
        paintArrowCell(p, arrowRect(true), Arrow::Right);
    }
    const Rect t = thumbRect();
    p.fill(t, colors::kWhite);
    if (falconLook()) {  // a thumb in relief
        p.frame(t, 1, colors::kBlack);
        relief(p, t.inset(1), true, 1);
        return;
    }
    p.frame(t, 2, colors::kBlack);
}

// Inverse of thumbPos: the pointer minus the grab offset gives the thumb's edge, hence the value.
void Slider::setFromPos(int pos) {
    const double span = trackLength() - thumbLength();
    double ratio = span > 0 ? (pos - grab_ - trackStart()) / span : 0;
    ratio = std::clamp(ratio, 0.0, 1.0);
    if (vertical_) ratio = 1 - ratio;
    const double v = clampStep(min_ + ratio * (max_ - min_));
    if (v == value_) return;
    value_ = v;
    repaint();
    if (onChange) onChange(v);
}

void Slider::arrowStep() {
    // Only while the pointer stays on the pressed arrow, as the scroll bars' buttons.
    if (arrowDir_ == 0 || !arrowRect(arrowDir_ > 0).contains(pointer_)) return;
    // The slider's step, or a hundredth of its range when it has none.
    const double step = step_ > 0 ? step_ : (max_ - min_) / 100;
    const double v = clampStep(arrowTo ? arrowTo(value_, arrowDir_) : value_ + arrowDir_ * step);
    if (v == value_) return;
    value_ = v;
    repaint();
    if (onChange) onChange(v);
}

// Arrow held: a step after kRepeatDelayMs, then every kRepeatMs, until mouseUp cancels the timer.
void Slider::armRepeat(double ms) {
    if (Desktop* d = desktop())
        d->repeat(repeat_, ms, kRepeatMs, [this] {
            if (arrowDir_ == 0) return false;
            arrowStep();
            return true;
        });
}

// A press starts a gesture (onGestureStart), ended by mouseUp or mouseCancel: either an arrow cell (one step, then
// the repeat) or the track/thumb (a drag).
void Slider::mouseDown(const MouseEvent& e) {
    if (e.button == MouseButton::Right) {
        if (onContext) onContext(e.pos);
        return;
    }
    if (e.button != MouseButton::Left) return;
    if (wheeling_) {  // a turn of the wheel just before: its gesture closed first
        if (Desktop* d = desktop()) d->cancel(wheelEnd_);
        wheeling_ = false;
        if (onGestureEnd) onGestureEnd();
    }
    if (onGestureStart) onGestureStart();
    if (arrows()) {
        // The cell up to the track's frame, which shares its inner rule.
        const Rect r = bounds();
        arrowDir_ = e.pos.x < r.x + kArrowInset ? -1 : e.pos.x >= r.right() - kArrowInset ? 1 : 0;
        if (arrowDir_ != 0) {
            pointer_ = e.pos;
            arrowStep();
            armRepeat(kRepeatDelayMs);
            return;
        }
    }
    // A press on the thumb keeps the point where it was grabbed; a press on the track centres the thumb on the
    // pointer at once.
    dragging_ = true;
    const int tp = thumbPos(), len = thumbLength(), pos = vertical_ ? e.pos.y : e.pos.x;
    if (pos >= tp && pos < tp + len) {
        grab_ = pos - tp;
    } else {
        grab_ = len / 2;
        setFromPos(pos);
    }
}

void Slider::mouseDrag(const MouseEvent& e) {
    pointer_ = e.pos;
    if (dragging_) setFromPos(vertical_ ? e.pos.y : e.pos.x);
}

void Slider::mouseUp(const MouseEvent&) {
    if (arrowDir_ != 0) {
        arrowDir_ = 0;
        if (Desktop* d = desktop()) d->cancel(repeat_);
        if (onGestureEnd) onGestureEnd();
        return;
    }
    if (!dragging_) return;
    dragging_ = false;
    if (onGestureEnd) onGestureEnd();
}

// The release ignores where it happens (ScrollBar's too): it ends the gesture and stops the repeat of an arrow.
void Slider::mouseCancel() { mouseUp({}); }

bool Slider::mouseWheel(const WheelEvent& e) {
    if (!wheel_ || !enabled() || dragging_ || arrowDir_ != 0) return false;
    // dy < 0: the wheel turned up (away from you); a wheel that only gives dx (Shift on some systems) the same way.
    const double d = e.dy != 0 ? e.dy : e.dx;
    if (d == 0) return true;
    const int dir = d < 0 ? 1 : -1;
    const double step = step_ > 0 ? step_ : (max_ - min_) / 100;
    double v = value_;
    if (e.mods.ctrl) v += dir * step;  // the finest
    else {
        const int times = e.mods.shift ? 10 : 1;
        for (int k = 0; k < times; ++k) v = arrowTo ? arrowTo(v, dir) : v + dir * step;
    }
    v = clampStep(v);
    if (v == value_) return true;
    Desktop* desk = desktop();
    if (!wheeling_) {
        wheeling_ = true;
        if (onGestureStart) onGestureStart();
    }
    value_ = v;
    repaint();
    if (onChange) onChange(v);
    // The gesture ends a moment after the last notch (one undo step for a turn of the wheel); without a desktop, at
    // once.
    if (desk) {
        desk->cancel(wheelEnd_);
        // The timer may outlive the slider when it left its desktop before being destroyed: it then does nothing.
        if (!alive_) alive_ = std::make_shared<char>();
        wheelEnd_ = desk->after(kWheelGestureMs, [this, alive = std::weak_ptr<char>(alive_)] {
            if (alive.expired()) return;
            wheelEnd_ = 0;
            wheeling_ = false;
            if (onGestureEnd) onGestureEnd();
        });
    } else {
        wheeling_ = false;
        if (onGestureEnd) onGestureEnd();
    }
    return true;
}

// -------------------------------------------------------------------------------------------- ValueField

void ValueField::setText(std::string t) {
    if (t == text_) return;
    text_ = std::move(t);
    repaint();
}

void ValueField::setMask(std::string mask) {
    if (mask == mask_) return;
    // The typed digits fill the old mask's positions: with fewer positions, maskDisplay would place them outside it.
    endEdit(false);
    mask_ = std::move(mask);
    repaint();
}

void ValueField::setPx(int px) {
    px_ = px;
    repaint();
}

void ValueField::setMinChars(int n) {
    minChars_ = n;
    repaint();
}

void ValueField::setPadChars(int n) {
    padChars_ = n;
    repaint();
}

void ValueField::setFace(Face f) {
    if (f == face_) return;
    face_ = f;
    repaint();
}

void ValueField::setCentered(bool c) {
    if (c == centered_) return;
    centered_ = c;
    repaint();
}

void ValueField::setEditable(bool e) {
    if (e == editable_) return;
    if (!e && editing_) endEdit(false);
    editable_ = e;
    repaint();
}

void ValueField::setDim(bool d) {
    if (d == dim_) return;
    if (d && editing_) endEdit(false);
    dim_ = d;
    hover_ = hover_ && !d;
    repaint();
}

double ValueField::charWidth() const noexcept { return Font::advance(px_, face_); }

double ValueField::naturalWidth() const noexcept {
    return (std::max(minChars_, Font::length(text_)) + padChars_) * charWidth();
}

std::string ValueField::tipAt(Point) const {
    if (!tip().empty()) return tip();
    return editable_ && !dim_ ? "Click to type a value" : std::string();
}

void ValueField::mouseEnter() {
    hover_ = true;
    repaint();
}

void ValueField::mouseExit() {
    hover_ = false;
    repaint();
}

void ValueField::mouseDown(const MouseEvent& e) {
    if (e.button != MouseButton::Left || editing_) return;
    beginEdit();
}

void ValueField::beginEdit() {
    if (!editable_ || dim_ || editing_) return;
    editing_ = true;
    const std::string init = wholeText_ && mask_.empty() ? text_ : firstNumber(text_);
    // With a mask: the current number split at its point (or comma) into integer and decimal digits, each part cut
    // to the mask's '9' positions on its side of the point (the last integer digits, the first decimals). Without a
    // mask: the old text (or its first number), selected, so that the first character typed replaces it.
    if (!mask_.empty()) {
        std::string e0 = init, d0;
        for (char& c : e0)
            if (c == ',') c = '.';
        const size_t dot = e0.find('.');
        if (dot != std::string::npos) {
            d0 = e0.substr(dot + 1);
            e0 = e0.substr(0, dot);
        }
        int left = 0, right = 0;
        const size_t mdot = mask_.find('.');
        for (size_t i = 0; i < mask_.size(); ++i)
            if (mask_[i] == '9') (mdot == std::string::npos || i < mdot ? left : right)++;
        ent_.clear();
        dec_.clear();
        for (char c : e0)
            if (isDigit(char32_t(c))) ent_ += c;
        for (char c : d0)
            if (isDigit(char32_t(c))) dec_ += c;
        if (int(ent_.size()) > left) ent_ = ent_.substr(ent_.size() - size_t(left));
        if (int(dec_.size()) > right) dec_.resize(size_t(right));
        afterDot_ = false;
        cols_ = int(mask_.size());
    } else {
        free_ = init;
        selected_ = !free_.empty();
        cols_ = std::max(1, int(std::lround(bounds().w / charWidth())));
    }
    hover_ = false;
    repaint();
    if (Desktop* d = desktop()) d->setKeyFocus(this);
}

// The integer digits fill the positions left of the point from the right, the decimals those right of it from the
// left: "999.9" with 12 and 5 shows "_12.5".
std::string ValueField::maskDisplay() const {
    std::string buf = mask_;
    std::vector<size_t> left, right;
    const size_t dot = mask_.find('.');
    for (size_t i = 0; i < mask_.size(); ++i) {
        if (mask_[i] != '9') continue;
        buf[i] = '_';
        (dot == std::string::npos || i < dot ? left : right).push_back(i);
    }
    // At most as many digits as positions on each side (beginEdit and keyDown keep it so; setMask ends the input).
    const size_t ne = std::min(ent_.size(), left.size()), nd = std::min(dec_.size(), right.size());
    for (size_t i = 0; i < ne; ++i) buf[left[left.size() - ne + i]] = ent_[ent_.size() - ne + i];
    for (size_t i = 0; i < nd; ++i) buf[right[i]] = dec_[i];
    return buf;
}

std::string ValueField::shownText() const {
    if (!editing_) return text_;
    return mask_.empty() ? free_ : maskDisplay();
}

std::string ValueField::maskRead() const {
    std::string s = ent_.empty() ? "0" : ent_;
    if (mask_.find('.') != std::string::npos && !dec_.empty()) s += "." + dec_;
    return s;
}

// Masked input, as the prototype's maskEdit places it: with a point, at the point while the integer part is typed,
// then after the last decimal; without a point, at the n-th free position for n digits typed; after the mask's last
// digit position once that part is full (before a unit that follows it, " Hz").
int ValueField::caretChar() const {
    const RawText raw;  // typed text
    if (mask_.empty()) return Font::length(free_);
    std::vector<int> left, right;
    const size_t dot = mask_.find('.');
    for (size_t i = 0; i < mask_.size(); ++i)
        if (mask_[i] == '9') (dot == std::string::npos || i < dot ? left : right).push_back(int(i));
    const size_t last = mask_.find_last_of('9');
    const int end = last == std::string::npos ? int(mask_.size()) : int(last) + 1;
    if (dot == std::string::npos) return ent_.size() < left.size() ? left[ent_.size()] : end;
    if (afterDot_) return dec_.size() < right.size() ? right[dec_.size()] : end;
    return int(dot);
}

bool ValueField::keyDown(const KeyEvent& e) {
    if (!editing_) return false;
    if (e.key == Key::Enter) {
        endEdit(true);
        return true;
    }
    if (e.key == Key::Escape) {
        endEdit(false);
        return true;
    }
    if (!mask_.empty()) {
        // Digits go to the integer part until '.' or ',' is typed, then to the decimals, each up to its number of
        // positions; Backspace erases the decimals, then the point, then the integer digits.
        int left = 0, right = 0;
        const size_t dot = mask_.find('.');
        for (size_t i = 0; i < mask_.size(); ++i)
            if (mask_[i] == '9') (dot == std::string::npos || i < dot ? left : right)++;
        if (e.key == Key::Backspace) {
            if (!dec_.empty()) dec_.pop_back();
            else if (afterDot_) afterDot_ = false;
            else if (!ent_.empty()) ent_.pop_back();
        } else if (e.key == Key::Character && isDigit(e.ch)) {
            if (afterDot_) {
                if (int(dec_.size()) < right) dec_ += char(e.ch);
            } else if (int(ent_.size()) < left) {
                ent_ += char(e.ch);
            }
        } else if (e.key == Key::Character && (e.ch == '.' || e.ch == ',') && dot != std::string::npos) {
            afterDot_ = true;
            dec_.clear();
        }
        repaint();
        return true;  // the rest is rejected
    }
    // Without a mask: printable ASCII at the end, up to the input's width; a key replaces a selected old value.
    if (e.key == Key::Backspace) {
        if (selected_) free_.clear();
        else popUtf8(free_);  // the old value may hold a letter of several bytes ("µs"): taken off whole
        selected_ = false;
    } else if (e.key == Key::Character && e.ch >= 0x20 && e.ch < 0x7F) {
        if (selected_) free_.clear();
        selected_ = false;
        const RawText raw;
        if (Font::length(free_) < cols_) free_ += char(e.ch);
    }
    repaint();
    return true;
}

void ValueField::endEdit(bool apply) {
    if (!editing_) return;
    editing_ = false;
    std::string txt = mask_.empty() ? free_ : maskRead();
    while (!txt.empty() && txt.back() == ' ') txt.pop_back();
    while (!txt.empty() && txt.front() == ' ') txt.erase(txt.begin());
    // editing_ is already false, so the focusLost this triggers does not end the input a second time.
    if (Desktop* d = desktop(); d && d->keyFocus() == this) d->setKeyFocus(nullptr);
    repaint();
    // The action may destroy this field (a box closed, a window rebuilt): it runs from a copy, nothing after it.
    if (apply && onCommit) {
        const auto commit = onCommit;
        commit(txt);
    }
}

void ValueField::focusLost() {
    if (editing_) endEdit(true);
}

void ValueField::focusDropped() { endEdit(false); }

// Two states: the input being typed (white field, cursor or selection), or the value with its underscores (reverse
// video on hover).
void ValueField::paint(Painter& p) {
    const ClipScope clip(p, drawnBounds());  // a value longer than the field stays inside it
    const Rect r = bounds();
    const double cw = charWidth();
    const Box& b = box();
    const double top = b.y + (b.h - px_) / 2;
    // While typing: white field, the input drawn from the left of the last cols_ character cells (a masked input
    // exactly as wide as its mask; centred in a centred field), the selected old value in reverse video, otherwise a
    // 1 px text cursor.
    if (editing_) {
        const RawText raw;  // typed text, drawn as it is
        const std::string shown = mask_.empty() ? free_ : maskDisplay();
        const double tw = mask_.empty() ? Font::width(shown, px_, 0, face_) : cols_ * cw;
        const double x = centered_      ? b.x + (b.w - tw) / 2
                         : mask_.empty() ? b.x + b.w - cols_ * cw
                                         : b.x + b.w - tw;
        p.fill(r, colors::kPaper);
        if (mask_.empty() && selected_) {
            const Rect sel = Box{x, b.y, Font::width(shown, px_, 0, face_), double(px_)}.snapped();
            p.fill(sel, colors::kBlack);
            p.text(shown, x, top, px_, colors::kWhite, 0, face_);
        } else {
            p.text(shown, x, top, px_, colors::kBlack, 0, face_);
            const int cx = snap(x + caretChar() * cw);
            p.fill({cx, r.y, 1, r.h}, colors::kBlack);
        }
        return;
    }
    const bool inverse = hover_ && editable_ && !dim_;
    const double tw = Font::width(text_, px_, 0, face_);
    const double x = centered_ ? b.x + (b.w - tw) / 2 : b.x + b.w - tw;
    // The unit that a mask puts after its last digit (" Hz"), or the one set without a mask, is not typed: the pointer
    // leaves it in normal video (Indus, 26/10/2026 03:51 and 15:25).
    const size_t last = mask_.find_last_of('9');
    std::string unit = last != std::string::npos ? mask_.substr(last + 1) : mask_.empty() ? unit_ : std::string();
    if (unit.size() > text_.size() || text_.compare(text_.size() - unit.size(), unit.size(), unit) != 0) unit.clear();
    const std::string value = text_.substr(0, text_.size() - unit.size());
    // Background and dashes on the box without the left padding (#susv, #kitSliders .val: origin and clip at the
    // content).
    const int left = snap(b.x + padChars_ * cw);
    const int inverseRight = unit.empty() ? r.right() : snap(x + Font::width(value, px_, 0, face_));
    if (inverse) p.fill({left, r.y, inverseRight - left, r.h}, colors::kBlack);
    if (editable_ && !inverse && !centered_) {
        // Dashes aligned right.
        // One per character cell, counted from the right edge; the cells under the text get none. Each dash is its
        // cell less 1 px of gap, 2 px high, 1 px above the bottom, cut at the left padding.
        const int right = r.right();
        const int typed = Font::length(text_);
        const int y = r.bottom() - 3;
        for (int k = typed;; ++k) {
            const int tileL = snap(right - (k + 1) * cw);
            const int tileR = snap(right - k * cw);
            if (tileR <= left) break;
            const int a = std::max(tileL, left), z = std::min(tileR - 1, right);
            if (z > a) p.fill({a, y, z - a, 2}, colors::kBlack);
        }
    }
    p.text(value, x, top, px_, inverse ? colors::kWhite : colors::kBlack, 0, face_);
    if (!unit.empty()) p.text(unit, x + Font::width(value, px_, 0, face_), top, px_, colors::kBlack, 0, face_);
}

void ValueField::setUnit(std::string u) {
    if (u == unit_) return;
    unit_ = std::move(u);
    repaint();
}

// ---------------------------------------------------------------------------------------------- TextField

void TextField::setText(std::string t) {
    if (t == text_) return;
    text_ = std::move(t);
    selected_ = focused_ && !text_.empty() && selected_;
    repaint();
}

void TextField::setPx(int px) {
    px_ = px;
    repaint();
}

void TextField::setLeftAligned(bool on) {
    left_ = on;
    repaint();
}

double TextField::naturalHeight() const noexcept { return Font::lineBox("0", px_).height(); }

void TextField::mouseDown(const MouseEvent& e) {
    if (e.button != MouseButton::Left) return;
    // A click focuses it with the cursor after the text (a name edited in its window); in the focused field, it drops
    // the selection.
    if (focused_ && !selected_) return;
    focused_ = true;
    selected_ = false;
    repaint();
    if (Desktop* d = desktop()) d->setKeyFocus(this);
}

void TextField::takeFocus() {
    focused_ = true;
    selected_ = !text_.empty();  // what is typed replaces the text there
    repaint();
    if (Desktop* d = desktop()) d->setKeyFocus(this);
}

// Only while focused: Enter (onEnter), Backspace and printable characters at the end of the text; Escape, and Tab
// when setPassesTab, go on to the box that holds the field; every other key is kept.
bool TextField::keyDown(const KeyEvent& e) {
    if (!focused_) return false;
    if (e.key == Key::Enter) {
        // The action may destroy this field (Enter closing the alert that holds it): it runs from a copy.
        if (onEnter) {
            const auto enter = onEnter;
            enter();
        }
        return true;
    }
    if (e.key == Key::Escape) return false;  // the box that holds it closes
    if (e.key == Key::Tab && passTab_) return false;
    // The text selected: End or Right keep it and put the cursor after it, to add to it (N-3).
    if (selected_ && (e.key == Key::End || e.key == Key::Right)) {
        selected_ = false;
        repaint();
        return true;
    }
    // Delete clears the selected text as Backspace does (N-3); the cursor at the end of a field has nothing after it.
    if (e.key == Key::Backspace || (e.key == Key::Delete && selected_)) {
        if (text_.empty()) return true;
        if (selected_)
            text_.clear();  // the selected text cleared at once
        else
            popUtf8(text_);
        selected_ = false;
    } else if (e.key == Key::Character && e.ch >= 0x20 && e.ch < 0x7F && !e.mods.ctrl) {
        const RawText raw;  // the typed text's own length, never its translation
        if (selected_) text_.clear();  // the first character replaces the selected text
        selected_ = false;
        if (max_ > 0 && Font::length(text_) >= max_) return true;
        text_ += char(e.ch);
    } else {
        return true;  // the field keeps the keys (the prototype's stopPropagation)
    }
    repaint();
    if (onChange) onChange();
    return true;
}

void TextField::focusLost() {
    focused_ = false;
    selected_ = false;
    repaint();
}

// White field while typed in (on the window's ground otherwise), the row of underscores from the left (covered
// over the typed length), the text, and the cursor while focused.
void TextField::paint(Painter& p) {
    const RawText raw;  // typed by the user
    const Rect r = bounds();
    const Box& b = box();
    // White while typing, as a ValueField; otherwise on the window's background, grey in the colour look (Indus,
    // 23/11/2026 09:03, point 9, the instrument's name was the only white field there).
    if (focused_) p.fill(r, colors::kPaper);
    // Underscore cell: one character wide, in whole pixels (at least 4).
    const double cw = std::max(4.0, std::round(Font::advance(px_)));
    const int typed = Font::length(text_);
    const int y = r.bottom() - 3;
    for (int k = typed;; ++k) {  // pattern repeated from the left, covered over the length of the text
        const int a = snap(b.x + k * cw);
        if (a >= r.right()) break;
        const int z = std::min(snap(b.x + (k + 1) * cw) - 1, r.right());
        if (z > a) p.fill({a, y, z - a, 2}, colors::kBlack);
    }
    const double lh = naturalHeight();
    const double tx = left_ ? b.x : b.x + b.w - Font::width(text_, px_);
    if (focused_ && selected_ && !text_.empty()) {
        // Selected: the text in reverse video, as GEM shows a selection, over the line's height.
        const int x0 = std::max(r.x, int(std::floor(tx)));
        const int x1 = std::min(r.right(), int(std::ceil(tx + Font::width(text_, px_))));
        if (x1 > x0) p.fill({x0, r.y, x1 - x0, r.h}, colors::kBlack);
        p.text(text_, tx, b.y + (b.h - lh) / 2, px_, colors::kWhite);
    } else {
        p.text(text_, tx, b.y + (b.h - lh) / 2, px_, colors::kBlack);
    }
    if (focused_ && !selected_) {  // text cursor: after the last character
        const int cx = left_ ? std::min(snap(b.x + typed * cw), r.right() - 1) : r.right() - 1;
        p.fill({cx, r.y, 1, r.h}, colors::kBlack);
    }
}

// ---------------------------------------------------------------------------------------------- GroupBox

void GroupBox::setLegend(std::string l) {
    legend_ = std::move(l);
    repaint();
}

void GroupBox::setHint(std::string h) {
    if (h == hint_) return;
    hint_ = std::move(h);
    repaint();
}

void GroupBox::setHintFace(Face f) {
    if (f == hintFace_) return;
    hintFace_ = f;
    repaint();
}

void GroupBox::setOpacity(double a) {
    if (a == opacity_) return;
    opacity_ = a;
    repaint(extent());
}

double GroupBox::legendWidth() const noexcept {
    const std::string text = hint_.empty() ? legend_ : legend_ + " ";
    return 12 + Font::width(text, 16, 1) + Font::width(hint_, 12, 1, hintFace_);
}

void GroupBox::setLegendInset(int px) {
    inset_ = px;
    repaint();
}

Box GroupBox::legendBox() const noexcept { return {box().x + inset_, box().y, legendWidth(), double(kLegendHeight)}; }

void GroupBox::paint(Painter& p) {
    const Rect r = bounds();
    // f: the frame, 7 px below the box's top so that its top rule crosses the middle of the legend's line; gap: the
    // legend's box, which interrupts that rule.
    const Rect f{r.x, r.y + 7, r.w, r.h - 7};
    const Rect gap = legendBox().snapped();
    // The Color look (Indus, 02/12/2026 03:19): an etched groove, as the TOS 4 boxes draw it, a shadow rule
    // and a light one 1 px lower right, the top ones interrupted by the legend.
    if (falconLook()) {
        const auto rect = [&](const Rect& q, Color c) {
            if (legend_.empty()) {
                p.fill({q.x, q.y, q.w, 1}, c);
            } else {
                p.fill({q.x, q.y, gap.x - q.x, 1}, c);
                p.fill({gap.right(), q.y, q.right() - gap.right(), 1}, c);
            }
            p.fill({q.x, q.bottom() - 1, q.w, 1}, c);
            p.fill({q.x, q.y, 1, q.h}, c);
            p.fill({q.right() - 1, q.y, 1, q.h}, c);
        };
        rect({f.x + 1, f.y + 1, f.w - 1, f.h - 1}, colors::kPaper);  // (kWhite is the face in this look)
        rect({f.x, f.y, f.w - 1, f.h - 1}, colors::kShadow);
    } else
    // Top rule interrupted by the legend, then the other three sides.
    if (legend_.empty()) {
        p.fill({f.x, f.y, f.w, 2}, colors::kBlack);
    } else {
        p.fill({f.x, f.y, gap.x - f.x, 2}, colors::kBlack);
        p.fill({gap.right(), f.y, f.right() - gap.right(), 2}, colors::kBlack);
    }
    if (!falconLook()) {
        p.fill({f.x, f.bottom() - 2, f.w, 2}, colors::kBlack);
        p.fill({f.x, f.y, 2, f.h}, colors::kBlack);
        p.fill({f.right() - 2, f.y, 2, f.h}, colors::kBlack);
    }
    if (legend_.empty()) return;
    const std::string text = hint_.empty() ? legend_ : legend_ + " ";
    const double x = box().x + inset_ + 6;  // the legend's 6 px left padding
    const int baseline = snap(box().y + Font::ascent(16));
    p.textAt(text, x, baseline, 16, colors::kBlack, 1);
    // Note of the legend ("(per channel)"): 6×6 font, the 8×8 would bite into the rule.
    if (!hint_.empty()) p.textAt(hint_, x + Font::width(text, 16, 1), baseline, 12, colors::kHint, 1, hintFace_);
}

// ------------------------------------------------------------------------------------------- WindowFrame

// 2 px black border, 2 px of the white background, then the 2 px black inner rule: kInset (6 px) in all.
void WindowFrame::paint(Painter& p) {
    const Rect r = bounds();
    // The face, less the opaque contents that paint over it (a grid fills its own box), in up to four pieces
    // around the largest one in the area painted.
    Rect skip;
    const Rect area = r.intersect(p.clip());
    // `shown`: what the ancestors that clip their children leave of the area.
    const auto look = [&](const auto& self, const Widget& w, const Rect& shown) -> void {
        const Rect inside = w.clipsChildren() ? shown.intersect(w.childArea()) : shown;
        // Nothing under w meets the area: no part of its subtree can be left out (optimisation review 27/11/2026,
        // OU13).
        if (inside.empty()) return;
        for (const Widget* c : w.children()) {
            if (!c->visible() || c->opacity() < 1) continue;
            const Rect in = c->bounds().intersect(inside);
            if (!in.empty() && c->covers(c->bounds()) && (long long)in.w * in.h > (long long)skip.w * skip.h)
                skip = in;
            self(self, *c, inside);
        }
    };
    look(look, *this, area);
    if (skip.empty()) {
        p.fill(r, colors::kWhite);
    } else {
        if (skip.y > area.y) p.fill({area.x, area.y, area.w, skip.y - area.y}, colors::kWhite);
        if (skip.bottom() < area.bottom())
            p.fill({area.x, skip.bottom(), area.w, area.bottom() - skip.bottom()}, colors::kWhite);
        if (skip.x > area.x) p.fill({area.x, skip.y, skip.x - area.x, skip.h}, colors::kWhite);
        if (skip.right() < area.right())
            p.fill({skip.right(), skip.y, area.right() - skip.right(), skip.h}, colors::kWhite);
    }
    if (falconLook()) {
        // The Falcon look: a 1 px outline, the grey face in relief around the content.
        p.frame(r, 1, colors::kBlack);
        relief(p, r.inset(1), true, 2);
        relief(p, r.inset(kInset - 1), false, 1);
        return;
    }
    if (!prototypeLook()) {
        // GEM's OUTLINED box (the dialogs of Devpac 3, the alerts): a 1 px outline, 2 px of white, the box's
        // 2 px border; the content keeps its place (kInset).
        p.frame(r, 1, colors::kBlack);
        p.frame(r.inset(3), 2, colors::kBlack);
        return;
    }
    p.frame(r, 2, colors::kBlack);
    p.frame(r.inset(4), 2, colors::kBlack);
}

// ---------------------------------------------------------------------------------------------- TitleBar

void TitleBar::setTitle(std::string t) {
    if (t == title_) return;
    title_ = std::move(t);
    repaint();
}

void TitleBar::setBoxes(bool close, bool full) {
    close_ = close;
    full_ = full;
    repaint();
}

Rect TitleBar::closeRect() const noexcept {
    const Rect r = bounds();
    return close_ ? Rect{r.x, r.y, kBox, kBox} : Rect{r.x, r.y, 0, 0};
}

Rect TitleBar::fullRect() const noexcept {
    const Rect r = bounds();
    return full_ ? Rect{r.right() - kBox, r.y, kBox, kBox} : Rect{r.right(), r.y, 0, 0};
}

// 24 px white bar and its 2 px bottom rule; close box at the left, full box at the right, hatched middle with the
// title.
void TitleBar::paint(Painter& p) {
    const Rect r = bounds();
    p.fill({r.x, r.y, r.w, kBox}, colors::kWhite);
    p.fill({r.x, r.y + kBox, r.w, 2}, colors::kBlack);
    const Rect c = closeRect(), f = fullRect();
    // Each box: a 2 px rule on its inner side; the 8×8 glyph at twice its size, 16 × 14 px, centred in
    // the 22 px left beside it.
    const bool falcon = falconLook();  // boxes in relief, a plain grey bar
    if (close_) {
        p.fill({c.right() - 2, c.y, 2, kBox}, colors::kBlack);
        if (falcon) relief(p, {c.x, c.y, kBox - 2, kBox}, true, 2);
        doubledGlyph(p, kGlyphClose, {c.x, c.y, kBox - 2, kBox}, colors::kBlack);
    }
    if (full_) {
        p.fill({f.x, f.y, 2, kBox}, colors::kBlack);
        if (falcon) relief(p, {f.x + 2, f.y, kBox - 2, kBox}, true, 2);
        doubledGlyph(p, kGlyphFull, {f.x + 2, f.y, kBox - 2, kBox}, colors::kBlack);
    }
    const Rect mid{c.right(), r.y, f.x - c.right(), kBox};
    if (falcon) relief(p, mid, true, 2);
    else p.tile(mid, tiles::titleHatch(), {mid.x, mid.y});
    // Title on a white box with 12 px of padding on each side, centred in the hatched area.
    if (!title_.empty()) {
        // A title longer than the hatched area is cut at its edges: the close and full boxes stay.
        const ClipScope clip(p, mid);
        const double w = std::min(Font::width(title_, 16) + 24, double(mid.w));
        const double x = mid.x + (mid.w - w) / 2;
        if (!falcon) p.fill(Box{x, double(mid.y), w, double(kBox)}.snapped(), colors::kWhite);
        p.text(title_, x + 12, mid.y + 4, 16, colors::kBlack);
    }
}

void TitleBar::mouseDown(const MouseEvent& e) {
    pressed_ = 0;
    if (e.button != MouseButton::Left) return;
    if (closeRect().contains(e.pos)) pressed_ = 1;
    else if (fullRect().contains(e.pos)) pressed_ = 2;
    else if (movable_) {
        pressed_ = 3;
        if (onGrab) onGrab(e.pos);
    }
}

void TitleBar::mouseDoubleClick(const MouseEvent& e) {
    if (e.button != MouseButton::Left || closeRect().contains(e.pos) || fullRect().contains(e.pos)) return;
    if (pressed_ == 3 && onDrop) onDrop();  // the move its first press began ends where it is
    pressed_ = 0;
    if (const std::function<void()> f = onDoubleClick) f();  // copied first, as mouseUp
}

void TitleBar::mouseDrag(const MouseEvent& e) {
    if (pressed_ == 3 && onDrag) onDrag(e.pos);
}

void TitleBar::mouseUp(const MouseEvent& e) {
    const int was = pressed_;
    pressed_ = 0;
    // Each handler copied first, as Button does: the action may destroy the bar and its handlers with it (an alert's
    // close box, review 22/11/2026, R53).
    std::function<void()> f;
    if (was == 1 && closeRect().contains(e.pos)) f = onClose;
    else if (was == 2 && fullRect().contains(e.pos)) f = onFull;
    else if (was == 3) f = onDrop;
    if (f) f();
}

Pointer TitleBar::pointerAt(Point p) const noexcept {
    if (pressed_ == 3) return Pointer::Move;
    if (closeRect().contains(p)) return Pointer::Hand;
    return movable_ && !fullRect().contains(p) ? Pointer::Move : Pointer::Arrow;
}

std::string TitleBar::tipAt(Point p) const {
    if (closeRect().contains(p)) return closeTip_;
    if (fullRect().contains(p)) return fullTip_;
    return tip();
}

// -------------------------------------------------------------------------------------------- SizeBox

void SizeBox::paint(Painter& p) {
    const Rect r = bounds();
    // The cell where the edge bars cross: the 2 px rules of the arrow cells above and at its left; alone in
    // the corner of a window without bars, ruled all round. Raised in the Color look like the arrows and the title
    // bar's boxes (Indus, 20/11/2026 03:40). In it, the AES's size character of the system font (U+E006:
    // a block cut by a diagonal).
    p.fill(r, colors::kWhite);
    p.fill({r.x, r.y, r.w, 2}, colors::kBlack);
    p.fill({r.x, r.y, 2, r.h}, colors::kBlack);
    Rect in{r.x + 2, r.y + 2, r.w - 2, r.h - 2};
    if (!cell_) {
        p.fill({r.x, r.bottom() - 2, r.w, 2}, colors::kBlack);
        p.fill({r.right() - 2, r.y, 2, r.h}, colors::kBlack);
        in = r.inset(2);
    }
    if (falconLook()) relief(p, in, !pressed_, 1);
    // The 8x8 glyph at twice its size, as the close and full boxes draw theirs (Indus, 20/11/2026 16:11, « de
    // la même taille que celles de fermeture de fenêtre ou de mise en plein écran »).
    doubledGlyph(p, kGlyphSize, in, colors::kBlack);
}

void SizeBox::mouseDown(const MouseEvent& e) {
    pressed_ = e.button == MouseButton::Left;
    repaint();  // pushed in
    if (pressed_ && onGrab) onGrab(e.pos);
}

void SizeBox::mouseDrag(const MouseEvent& e) {
    if (pressed_ && onDrag) onDrag(e.pos);
}

void SizeBox::mouseUp(const MouseEvent&) {
    const bool was = pressed_;
    pressed_ = false;
    repaint();
    if (was && onRelease) onRelease();
}

// -------------------------------------------------------------------------------------------- FloatWindow

// Wires the title bar (close, full, move) and the size box (hidden until setResizable) to the window.
FloatWindow::FloatWindow() {
    setVisible(false);
    add(bar_);
    add(sizer_);
    sizer_.setVisible(false);
    sizer_.onGrab = [this](Point p) { sizeGrab_ = {bounds().w - p.x, bounds().h - p.y}; };
    sizer_.onDrag = [this](Point p) {
        full_ = false;
        resizeTo(p.x + sizeGrab_.x, p.y + sizeGrab_.y);
    };
    bar_.onFull = [this] { toggleFull(); };
    bar_.setBoxes(true, false);
    bar_.setMovable(true);
    bar_.onClose = [this] { requestClose(); };
    bar_.onGrab = [this](Point p) {
        grab_ = {p.x - bounds().x, p.y - bounds().y};
        from_ = want_ = {bounds().x, bounds().y};
    };
    // The window follows the pointer at the offset where its bar was grabbed, its left edge never negative and its
    // top never above the work area (mkWinDrag), its right and bottom edges never past the desktop's.
    // At a display scale that is not whole, it moves by steps of whole screen pixels from where it was grabbed, its
    // pixels copied instead of drawn again, and lands under the pointer at the release (Desktop::moveStep).
    bar_.onDrag = [this](Point p) {
        want_ = onDesktop(p.x - grab_.x, p.y - grab_.y);
        const Desktop* d = desktop();
        const Point s = d ? d->stepFrom(from_, want_) : want_;
        const Point at = onDesktop(s.x, s.y);
        moveBy(at.x - bounds().x, at.y - bounds().y);
    };
    bar_.onDrop = [this] {
        moveBy(want_.x - bounds().x, want_.y - bounds().y);
        if (Desktop* d = desktop()) d->dropped(*this);  // copied to the nearest screen pixel: drawn exactly
    };
}

Point FloatWindow::onDesktop(int x, int y) const noexcept {
    const Desktop* d = desktop();
    if (!d) return {std::max(0, x), std::max(0, y)};
    const Rect r = bounds();
    return {std::max(0, std::min(x, d->width() - r.w)), std::max(d->workTop(), std::min(y, d->height() - r.h))};
}

void FloatWindow::keepOnDesktop() {
    const Rect r = bounds();
    const Point at = onDesktop(r.x, r.y);
    if (at.x != r.x || at.y != r.y) moveBy(at.x - r.x, at.y - r.y);
}

void FloatWindow::fitOnDesktop() {
    // A smaller desktop (Indus, 15/11/2026 17:10, out of full screen): a resizable window larger than it
    // shrinks to it, a window filling it (toggleFull) fills the new one; then it is kept inside.
    const Desktop* d = desktop();
    if (d && resizable_ && onResize) {
        const Rect r = bounds();
        const int maxW = d->width(), maxH = d->height() - d->workTop();
        const int w = full_ ? maxW : std::max(minWidth(), std::min(r.w, maxW));
        const int h = full_ ? maxH : std::max(minHeight(), std::min(r.h, maxH));
        if (w != r.w || h != r.h) {
            if (full_) moveBy(-r.x, d->workTop() - r.y);
            onResize(w, h);
            placeSizeBox();
            repaint();
        }
    }
    keepOnDesktop();
}

void FloatWindow::place(const Box& b) {
    setBox(b);
    const Rect r = bounds();
    bar_.setBounds({r.x + kInset, r.y + kInset, r.w - 2 * kInset, TitleBar::kHeight});
    keepOnDesktop();  // grown near the right or bottom edge: moved back inside
    placeSizeBox();
}

void FloatWindow::open() {
    keepOnDesktop();
    setVisible(true);
    toFront();
}

void FloatWindow::close() {
    if (!visible()) return;
    setVisible(false);
    if (onClose) onClose();
}

void FloatWindow::setResizable(bool on) {
    resizable_ = on;
    sizer_.setVisible(on);
    bar_.setBoxes(true, on);
    placeSizeBox();
}

void FloatWindow::placeSizeBox() {
    if (!resizable_) return;
    const Rect r = bounds();
    if (edge_ > 0)
        sizer_.setBounds({r.right() - kInset - edge_, r.bottom() - kInset - edge_, edge_, edge_});
    else
        sizer_.setBounds({r.right() - SizeBox::kSize, r.bottom() - SizeBox::kSize, SizeBox::kSize, SizeBox::kSize});
    sizer_.toFront();
}

void FloatWindow::setEdgeBars(int thickness) {
    edge_ = std::max(0, thickness);
    sizer_.setCell(edge_ > 0);
    placeSizeBox();
}

Rect FloatWindow::edgeVBar() const noexcept {
    const Rect r = bounds();
    const int top = contentOrigin().y;
    return {r.right() - kInset - edge_, top, edge_, r.bottom() - kInset - edge_ - top};
}

Rect FloatWindow::edgeHBar() const noexcept {
    const Rect r = bounds();
    return {r.x + kInset, r.bottom() - kInset - edge_, r.w - 2 * kInset - edge_, edge_};
}

void FloatWindow::resizeTo(int w, int h) {
    const Rect r = bounds();
    int maxW = w, maxH = h;
    if (const Desktop* d = desktop()) {
        maxW = d->width() - r.x;
        maxH = d->height() - r.y;
    }
    w = std::max(minWidth(), std::min({w, maxW, maxWidth()}));
    h = std::max(minHeight(), std::min(h, maxH));
    if (w == r.w && h == r.h) return;
    if (onResize) onResize(w, h);
    placeSizeBox();
    repaint();
}

void FloatWindow::toggleFull() {
    if (!resizable_) return;
    const Desktop* d = desktop();
    if (!d) return;
    if (full_) {
        full_ = false;
        // Back to the place and size kept, rounded as the window was (they were truncated).
        const Rect b = before_.snapped();
        moveBy(b.x - bounds().x, b.y - bounds().y);
        if (onResize) onResize(b.w, b.h);
    } else {
        before_ = box();
        full_ = true;
        moveBy(-bounds().x, d->workTop() - bounds().y);
        if (onResize) onResize(std::max(minWidth(), std::min(d->width(), maxWidth())), d->height() - d->workTop());
    }
    keepOnDesktop();
    placeSizeBox();
    repaint();
}

FloatWindow* FloatWindow::topmost(const Widget& parent, bool escapeOnly) noexcept {
    const auto& v = parent.children();
    for (auto it = v.rbegin(); it != v.rend(); ++it) {
        auto* w = dynamic_cast<FloatWindow*>(*it);
        if (w && w->visible() && (!escapeOnly || w->closesOnEscape)) return w;
    }
    return nullptr;
}

// ------------------------------------------------------------------------------------------------ DeskIcon

void DeskIcon::setPicture(const Bitmap* data, const Bitmap* mask) noexcept {
    data_ = data;
    mask_ = mask;
    repaint();
}

void DeskIcon::setLetter(char c, int x, int y) noexcept {
    letter_ = c;
    letterAt_ = {x, y};
    repaint();
}

void DeskIcon::setName(std::string name, bool raw) {
    if (name == name_ && raw == rawName_) return;
    name_ = std::move(name);
    rawName_ = raw;
    repaint();
}

void DeskIcon::setSelected(bool on) {
    if (on == selected_) return;
    selected_ = on;
    repaint();
}

bool DeskIcon::hit(Point p) const noexcept {
    // The picture or the name box, as the AES finds an icon (objc_find): not the desktop beside the picture.
    const Rect b = bounds();
    const Rect picture{b.x + (kW - kPicture) / 2, b.y, kPicture, kPicture};
    return picture.contains(p) || Rect{b.x, b.y + kPicture, kW, kNameH}.contains(p);
}

// The picture centred at the top of the box, the name in the box below it, centred on a whole pixel. Everything at
// kZoom: a rectangle kZoom px high for each run of lit pixels of a row of the picture, a square of kZoom
// px for each pixel of the letter and of the name, at kZoom times its place in the icon of the AES.
void DeskIcon::paint(Painter& p) {
    const Rect b = bounds();
    const int px = b.x + (kW - kPicture) / 2;
    auto zoomed = [&p, px, &b](const Bitmap& m, Color c) {
        for (int r = 0; r < m.h; ++r)
            for (int k = 0; k < m.w;) {
                if (!m.at(k, r)) {
                    ++k;
                    continue;
                }
                const int k0 = k;
                while (k < m.w && m.at(k, r)) ++k;
                p.fill({px + kZoom * k0, b.y + kZoom * r, kZoom * (k - k0), kZoom}, c);
            }
    };
    // Selected: black where the mask is, the picture in white, the name white on black.
    const Color paper = selected_ ? colors::kBlack : colors::kPaper, ink = selected_ ? colors::kPaper : colors::kBlack;
    if (mask_ && tint_ && falconLook() && !selected_) {  // the picture in colour
        for (int r = 0; r < mask_->h; ++r)
            for (int k = 0; k < mask_->w; ++k)
                if (mask_->at(k, r)) p.fill({px + kZoom * k, b.y + kZoom * r, kZoom, kZoom}, tint_(k, r));
    } else if (mask_) {
        zoomed(*mask_, paper);  // white in both looks (Indus, 15/11/2026 16:41)
    }
    if (data_) zoomed(*data_, ink);
    if (letter_) {  // the top of the 6×6 cell at letterAt_
        const Font::Raster g = Font::raster(8, Font::glyph(char32_t(uint8_t(letter_))), 0, Face::kSmall);
        for (int r = 0; r < g.count; ++r)
            for (int k = 0; k < 16; ++k)
                if (g.bits(r) & (0x8000 >> k))
                    p.fill({px + kZoom * (letterAt_.x + g.shift + k), b.y + kZoom * (letterAt_.y + r), kZoom, kZoom},
                           colors::kBlack);
    }
    p.fill({b.x, b.y + kPicture, kW, kNameH}, paper);  // white in both looks
    // The name as Painter::text draws it in its 72 × 8 box (translated, centred, on the baseline of its line box),
    // each pixel at kZoom.
    const std::string_view shown = rawName_ ? std::string_view(name_) : uiText(name_);
    const int left = int(std::floor((kW / kZoom - Font::width(shown, 8, 0, Face::kSmall)) / 2));
    const int baseline = Font::lineBox(shown, 8, Face::kSmall).ascent;
    double pen = left;
    for (size_t pos = 0; pos < shown.size();) {
        const char32_t cp = nextCodepoint(shown, pos);
        const GlyphPos at = glyphPos(pen);
        pen += Font::advance(cp, 8, Face::kSmall);
        if (cp == ' ' || cp == 0xA0) continue;
        const Font::Raster g = Font::raster(8, Font::glyph(cp), at.quarter, Face::kSmall);
        for (int r = 0; r < g.count; ++r)
            for (int k = 0; k < 16; ++k)
                if (g.bits(r) & (0x8000 >> k))
                    p.fill({b.x + kZoom * (at.x + g.shift + k), b.y + kPicture + kZoom * (baseline + g.top + r), kZoom,
                            kZoom},
                           ink);
    }
}

Point DeskIcon::landing(Point pointer) const noexcept { return snapped({pointer.x - grab_.x, pointer.y - grab_.y}); }

Point DeskIcon::snapped(Point topLeft) const noexcept {
    if (!gridOn_) {
        const int x = std::clamp(topLeft.x, limits_.x, std::max(limits_.x, limits_.right() - kW));
        const int y = std::clamp(topLeft.y, limits_.y, std::max(limits_.y, limits_.bottom() - kH));
        return {x, y};
    }
    // Nearest cell (a half towards the right or the bottom), within the first and last cells whose icon lies wholly
    // inside the limits (the gap of the last one may go past them).
    auto cell = [](int v, int origin, int pitch, int size, int lo, int hi) {
        const int first = static_cast<int>(std::ceil(double(lo - origin) / pitch));
        const int last = std::max(first, static_cast<int>(std::floor(double(hi - size - origin) / pitch)));
        const int k = static_cast<int>(std::floor(double(v - origin) / pitch + 0.5));
        return origin + std::clamp(k, first, last) * pitch;
    };
    return {cell(topLeft.x, grid_.x, kCellW, kW, limits_.x, limits_.right()),
            cell(topLeft.y, grid_.y, kCellH, kH, limits_.y, limits_.bottom())};
}

Rect DeskIcon::dragRect() const noexcept { return {at_.x, at_.y, kW, kH}; }

void DeskIcon::repaintDrag() noexcept { repaint(dragRect()); }

void DeskIcon::paintDrag(Painter& p) const {
    if (!drag_) return;
    // Dotted outlines of the picture and of the name box, as the GEM desktop drags an icon (one pixel in two).
    auto dotted = [&p](const Rect& r) {
        for (int x = r.x; x < r.right(); ++x)
            for (const int y : {r.y, r.bottom() - 1})
                if ((x + y) % 2 == 0) p.pixel(x, y, colors::kBlack);
        for (int y = r.y + 1; y < r.bottom() - 1; ++y)
            for (const int x : {r.x, r.right() - 1})
                if ((x + y) % 2 == 0) p.pixel(x, y, colors::kBlack);
    };
    dotted({at_.x + (kW - kPicture) / 2, at_.y, kPicture, kPicture});
    dotted({at_.x, at_.y + kPicture, kW, kNameH});
}

void DeskIcon::mouseDown(const MouseEvent& e) {
    if (e.button != MouseButton::Left) return;
    pressed_ = true;
    drag_ = false;
    wandered_ = false;
    pressAt_ = e.pos;
    grab_ = {e.pos.x - bounds().x, e.pos.y - bounds().y};
    at_ = {bounds().x, bounds().y};
}

void DeskIcon::mouseDrag(const MouseEvent& e) {
    if (!pressed_) return;
    // Beyond a few pixels, the press is a drag even if the icon stays in its cell: its release is not a click.
    wandered_ = wandered_ || std::abs(e.pos.x - pressAt_.x) > 2 || std::abs(e.pos.y - pressAt_.y) > 2;
    const Point to = landing(e.pos);
    if (!drag_ && to.x == bounds().x && to.y == bounds().y) return;  // not moved yet: maybe a click
    if (drag_) repaintDrag();
    drag_ = true;
    at_ = to;
    repaintDrag();
    if (onDragOver) onDragOver(e.pos);
}

// The drop: the outline goes, the icon moves to its landing place and onMoved tells the owner.
void DeskIcon::mouseUp(const MouseEvent& e) {
    const bool moved = drag_, was = pressed_;
    pressed_ = false;
    if (!moved) {
        if (was && !wandered_ && onClick) onClick();
        return;
    }
    repaintDrag();
    drag_ = false;
    if (onDragEnd) onDragEnd();
    if (onDrop && onDrop(e.pos)) return;  // taken by what it was dropped on
    if (at_.x == bounds().x && at_.y == bounds().y) return;
    if (canLand && !canLand(at_)) return;
    moveBy(at_.x - bounds().x, at_.y - bounds().y);
    if (onMoved) onMoved(at_);
}

void DeskIcon::mouseDoubleClick(const MouseEvent&) {
    if (!drag_ && onDoubleClick) onDoubleClick();
}

// No drop: the outline goes and the icon stays at its place.
void DeskIcon::mouseCancel() {
    pressed_ = false;
    if (!drag_) return;
    repaintDrag();
    drag_ = false;
    if (onDragEnd) onDragEnd();
}

}  // namespace stym::gemui
