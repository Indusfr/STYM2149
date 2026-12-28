// STYM2149 — gemui: GEM alert and prompt boxes
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Alert (Alert.h): layout of the blocks of a box, painting, keyboard (Enter, Escape, Tab) and the
// rows of choices, checks and fields.
#include "gemui/Alert.h"

#include <algorithm>
#include <cmath>

#include "gemui/AlertIcons.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "gemui/Menu.h"

namespace stym::gemui {
namespace {

constexpr int kPadX = 32, kPadY = 24, kTightPadY = 16;  // kTightPadY
// The corner button from the right border: in line with the right edge of the content, the picture's
// margin (Indus, 16/11/2026 08:32: 8 px before, too close to the border).
constexpr int kCornerGap = kPadX;
constexpr int kParagraphGap = 16;  // .alert p: margin-bottom
constexpr int kButtonsGap = 18;    // .alertbtns: margin-top (collapsed with the paragraph's margin: the larger wins)
constexpr int kButtonSpacing = 14; // .alertbtns: gap
// #promptWin: buttons inline below the field's paragraph, without .alertbtns, separated by a space (8 px).
constexpr int kInlineButtonSpacing = 8;
// Choice rows: radio buttons one space apart, label followed by a space, 10 px between the rows.
constexpr int kOptionSpacing = 8, kLabelGap = 8, kChoiceRowGap = 10;
// The image of an alert: each of its pixels a 2 × 2 square (as the desktop icons), 16 px before the text.
constexpr int kIconZoom = 2, kIconGap = 16;
constexpr int kIconSide = kAlertIconSize * kIconZoom;
// Check rows: 22 px each, the 16 px box then a space before the label; field rows: 10 px apart.
constexpr int kPairPitch = 20;  // read-only rows
constexpr int kCheckRowH = 22, kCheckBox = 16, kCheckGap = 8, kFieldRowGap = 10;

// Wrapping at spaces (fixed-pitch font: a number of characters per line).
// Greedy; a word longer than a line stays whole on its own line.
std::vector<std::string> wrap(const std::string& text, int maxChars) {
    std::vector<std::string> out;
    if (maxChars <= 0 || Font::length(text) <= maxChars) {
        out.push_back(text);
        return out;
    }
    std::string line, word;
    auto flush = [&] {
        if (!line.empty()) out.push_back(line);
        line.clear();
    };
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t sp = text.find(' ', pos);
        word = text.substr(pos, sp == std::string::npos ? std::string::npos : sp - pos);
        const std::string tryLine = line.empty() ? word : line + " " + word;
        if (!line.empty() && Font::length(tryLine) > maxChars) {
            flush();
            line = word;
        } else {
            line = tryLine;
        }
        if (sp == std::string::npos) break;
        pos = sp + 1;
    }
    flush();
    return out;
}

// A value of the read-only rows: wrapped at spaces, a word longer than a line cut into lines of maxChars.
std::vector<std::string> wrapCut(const std::string& text, int maxChars) {
    std::vector<std::string> out;
    for (std::string& part : wrap(text, maxChars)) {
        while (maxChars > 0 && Font::length(part) > maxChars) {
            size_t i = 0;
            for (int k = 0; k < maxChars && i < part.size(); ++k)
                do ++i;
                while (i < part.size() && (uint8_t(part[i]) & 0xC0) == 0x80);  // whole UTF-8 characters
            out.push_back(part.substr(0, i));
            part.erase(0, i);
        }
        out.push_back(std::move(part));
    }
    return out;
}

}  // namespace

Alert& Alert::show(Desktop& d, std::unique_ptr<Alert> a) {
    const bool over = a->spec_.overPopups;
    a->layout(d);
    Alert& ref = *a;
    d.openModal(std::move(a), over);
    if (ref.spec_.animate) ref.nextFrame();
    if (ref.spec_.actionLit && ref.spec_.action && ref.spec_.actionButton >= 0 &&
        ref.spec_.actionButton < int(ref.buttons_.size()))
        d.repeat(ref.lit_, 200, 200, [&ref] {
            ref.syncAction();
            return true;
        });
    if (!ref.fields_.empty()) ref.fields_.front()->takeFocus();  // typing goes into the first field
    else ref.focusField(1);  // or into the first choice row's
    return ref;
}

Alert& Alert::open(Desktop& d, Spec spec, Done done) {
    return show(d, std::make_unique<Alert>(std::move(spec), std::move(done)));
}

void Alert::desktopResized() {
    if (Desktop* d = desktop()) {
        layout(*d);
        d->invalidateAll();
    }
}

// A check row: the GEM check box, the cross of the CROSSED state while on, then the label; grey while
// disabled. A click on the box or the label switches it.
class Alert::CheckRow : public Widget {
public:
    std::string label;
    bool on = false, enabled = true;
    std::function<void()> pressed;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const MouseEvent& e) override {
        if (e.button == MouseButton::Left && enabled && pressed) pressed();
    }
    void paint(Painter& p) override {
        const Rect r = bounds();
        const Rect box{r.x, r.y + (r.h - kCheckBox) / 2, kCheckBox, kCheckBox};
        const Color ink = enabled ? colors::kBlack : colors::kGreyDisabled;
        CheckBox::paintSquare(p, box, on, ink);
        p.textAt(label, r.x + kCheckBox + kCheckGap, snap(r.y + (r.h - 16) / 2.0 + Font::ascent(16)), 16, ink);
    }
};

Alert& Alert::open(Desktop& d, Spec spec, Filled filled) {
    auto a = std::make_unique<Alert>(std::move(spec), Done{});
    a->filled_ = std::move(filled);
    return show(d, std::move(a));
}

void Alert::mouseDown(const MouseEvent& e) {
    if (e.button != MouseButton::Left) return;
    grabbing_ = true;
    grab_ = e.pos;
}

void Alert::mouseDrag(const MouseEvent& e) {
    Desktop* d = desktop();
    if (!grabbing_ || !d || (e.pos.x == grab_.x && e.pos.y == grab_.y)) return;
    moved_ = {moved_.x + e.pos.x - grab_.x, moved_.y + e.pos.y - grab_.y};
    grab_ = e.pos;
    layout(*d);
    d->modalMoved();
}

void Alert::mouseUp(const MouseEvent&) { grabbing_ = false; }

bool Alert::checked(size_t i) const noexcept { return i < checkRows_.size() && checkRows_[i]->on; }

void Alert::flipCheck(size_t i) {
    if (i >= checkRows_.size() || !checkRows_[i]->enabled) return;
    CheckRow& r = *checkRows_[i];
    r.on = !r.on;
    spec_.checks[i].on = r.on;
    r.repaint();
    if (spec_.onCheck) spec_.onCheck(i, r.on);
}

void Alert::setCheck(size_t i, bool on, bool enabled) {
    if (i >= checkRows_.size()) return;
    CheckRow& r = *checkRows_[i];
    r.on = spec_.checks[i].on = on;
    r.enabled = spec_.checks[i].enabled = enabled;
    r.repaint();
}

std::optional<Rect> Alert::checkRect(size_t i) const {
    if (i >= checkRows_.size()) return std::nullopt;
    return checkRows_[i]->bounds();
}

TextField* Alert::field(size_t i) noexcept { return i < fields_.size() ? fields_[i].get() : nullptr; }

// The fields in the order of Tab: those of the choice rows, then the field rows; a choice row's field
// scrolled out of sight is brought into it.
void Alert::focusField(int dir) {
    std::vector<std::pair<TextField*, int>> order;  // the field, its choice row (-1: a field row)
    for (size_t r = 0; r < choiceFields_.size(); ++r)
        if (choiceFields_[r]) order.emplace_back(choiceFields_[r].get(), int(r));
    for (auto& f : fields_) order.emplace_back(f.get(), -1);
    const int n = int(order.size());
    if (n == 0) return;
    int at = -1;
    for (int i = 0; i < n; ++i)
        if (desktop() && desktop()->keyFocus() == order[size_t(i)].first) at = i;
    const int next = at < 0 ? (dir > 0 ? 0 : n - 1) : (at + dir + n) % n;
    if (const int r = order[size_t(next)].second; r >= 0 && !choiceShown(size_t(r)) && spec_.choiceRows > 0)
        scrollChoicesTo(r < choiceScroll_ ? r : r - spec_.choiceRows + 1);
    order[size_t(next)].first->takeFocus();
}

// The field that had the focus, scrolled out of sight, takes it back as it comes into sight again (review of
// 26/12/2026, T1: typing went nowhere after a scroll there and back).
void Alert::scrollChoicesTo(int first) {
    first = std::clamp(first, 0, choiceScrollMax_);
    if (first == choiceScroll_) return;
    choiceScroll_ = first;
    Desktop* d = desktop();
    for (size_t r = 0; d && r < choiceFields_.size(); ++r)
        if (choiceFields_[r] && d->keyFocus() == choiceFields_[r].get()) choiceFocus_ = int(r);
    if (d) layout(*d);
    if (d && choiceFocus_ >= 0 && size_t(choiceFocus_) < choiceFields_.size() && choiceShown(size_t(choiceFocus_)) &&
        !d->keyFocus())
        choiceFields_[size_t(choiceFocus_)]->takeFocus();
    repaint();
}

Alert& Alert::open(Desktop& d, Spec spec, Picked picked) {
    auto a = std::make_unique<Alert>(std::move(spec), Done{});
    a->picked_ = std::move(picked);
    return show(d, std::move(a));
}

void Alert::setLines(std::vector<Line> lines) {
    spec_.lines = std::move(lines);
    Desktop* d = desktop();
    if (!d) return;
    const Rect before = bounds();
    layout(*d);
    d->invalidate(before);  // a box that shrinks: what it covered shows again
    repaint();
}

void Alert::showTab(int i) {
    if (i < 0 || i >= int(tabButtons_.size()) || i == tab_) return;
    tabPicks_[size_t(tab_)] = picks_;
    tab_ = i;
    for (size_t k = 0; k < tabButtons_.size(); ++k) tabButtons_[k]->setOn(int(k) == i);
    for (size_t r = 0; r < options_.size() && r < tabPicks_[size_t(i)].size(); ++r) pick(r, tabPicks_[size_t(i)][r]);
    if (Desktop* d = desktop()) layout(*d);
    repaint();
}

// The buttons (the row at the bottom, then the options of each choice row) are children owned by the box.
Alert::Alert(Spec spec, Done done) : spec_(std::move(spec)), done_(std::move(done)) {
    focus_ = spec_.focusButton >= 0 && spec_.focusButton < int(spec_.buttons.size()) ? spec_.focusButton : -1;
    for (int i = 0; i < int(spec_.buttons.size()); ++i) {
        auto b = std::make_unique<Button>(spec_.buttons[size_t(i)],
                                          i == spec_.defaultButton && spec_.markDefault ? Button::Style::Default : Button::Style::Normal);
        // Every button closes the box: GEM's EXIT border; the action button acts in place.
        b->setExit(!(i == spec_.actionButton && spec_.action));
        if (i == spec_.actionButton && spec_.action) {
            b->setOn(spec_.actionOn);
            if (spec_.actionIcon) {
                b->setText("");
                b->setIcon(spec_.actionOn && spec_.actionIconOn ? spec_.actionIconOn : spec_.actionIcon);
            }
            if (!spec_.actionTip.empty()) b->setTip(spec_.actionTip);
        }
        b->onClick = [this, i] { press(i); };
        add(*b);
        buttons_.push_back(std::move(b));
    }
    tab_ = spec_.tabs.empty() ? 0 : std::clamp(spec_.tab, 0, int(spec_.tabs.size()) - 1);
    for (int i = 0; i < int(spec_.tabs.size()); ++i) {
        auto b = std::make_unique<Button>(spec_.tabs[size_t(i)].label);
        b->setRadioLook(true);  // TOS 4's radio buttons, as Settings' tabs (Indus, 06/12/2026 03:38)
        b->setOn(i == tab_);
        b->onClick = [this, i] { showTab(i); };
        add(*b);
        tabButtons_.push_back(std::move(b));
    }
    for (size_t r = 0; r < spec_.choices.size(); ++r) {
        const Choice& c = spec_.choices[r];
        const int sel = std::clamp(c.selected, 0, std::max(0, int(c.options.size()) - 1));
        picks_.push_back(sel);
        std::vector<std::unique_ptr<Button>> row;
        if (c.popup) {  // one pop-up button, as wide as its widest option
            auto b = std::make_unique<Button>(std::string());
            b->setPopup(true);
            double widest = 0;
            for (const std::string& o : c.options) {
                b->setText(o);
                widest = std::max(widest, b->naturalWidth());
            }
            b->setMinWidth(std::ceil(widest));
            b->setText(c.options.empty() ? std::string() : c.options[size_t(sel)]);
            Button* btn = b.get();
            b->onClick = [this, r, btn] {
                std::vector<MenuItem> items;
                for (int i = 0; i < int(spec_.choices[r].options.size()); ++i) {
                    MenuItem it;
                    it.label = spec_.choices[r].options[size_t(i)];
                    it.pick = [this, r, i] { pick(r, i); };
                    items.push_back(std::move(it));
                }
                if (Desktop* d = desktop()) MenuList::open(*d, std::move(items), picks_[r], btn->box(), false, false, true);
            };
            add(*b);
            row.push_back(std::move(b));
            options_.push_back(std::move(row));
            continue;
        }
        for (int i = 0; i < int(c.options.size()); ++i) {
            auto b = std::make_unique<Button>(c.options[size_t(i)]);
            b->setOn(i == sel);
            b->onClick = [this, r, i] { pick(r, i); };
            add(*b);
            row.push_back(std::move(b));
        }
        options_.push_back(std::move(row));
    }
    // The fields of the choice rows, and the scroll bar of the first ones.
    for (const Choice& c : spec_.choices) {
        std::unique_ptr<TextField> t;
        if (c.fieldChars > 0) {
            t = std::make_unique<TextField>();
            t->setText(c.text);
            t->setLeftAligned(true);
            t->setPassesTab(true);
            t->setMaxChars(c.fieldMax > 0 ? c.fieldMax : c.fieldChars);
            t->onEnter = [this] { press(spec_.defaultButton); };
            add(*t);
        }
        choiceFields_.push_back(std::move(t));
    }
    if (spec_.choiceRows > 0 && std::min(spec_.scrollChoices, spec_.choices.size()) > size_t(spec_.choiceRows)) {
        choiceBar_ = std::make_unique<ScrollBar>();
        choiceBar_->setClosed(true);
        choiceBar_->onChange = [this](double v) { scrollChoicesTo(choiceScrollMax_ - int(std::lround(v))); };
        add(*choiceBar_);
    }
    // The picks of each tab: its own, clamped to the options, or those of the choice rows.
    for (const Spec::Tab& t : spec_.tabs) {
        std::vector<int> p = picks_;
        for (size_t r = 0; r < p.size() && r < t.picks.size(); ++r)
            p[r] = std::clamp(t.picks[r], 0, std::max(0, int(spec_.choices[r].options.size()) - 1));
        tabPicks_.push_back(std::move(p));
    }
    if (!tabPicks_.empty())
        for (size_t r = 0; r < options_.size(); ++r) {
            picks_[r] = tabPicks_[size_t(tab_)][r];
            showPick(r);
        }
    if (!spec_.title.empty()) {
        titleBar_ = std::make_unique<TitleBar>();
        titleBar_->setTitle(spec_.title);
        titleBar_->setBoxes(true, false);
        titleBar_->setMovable(true);
        titleBar_->onClose = [this] { finish(spec_.escapeButton); };
        titleBar_->onGrab = [this](Point p) { grab_ = p; };
        titleBar_->onDrag = [this](Point p) {
            Desktop* d = desktop();
            if (!d || (p.x == grab_.x && p.y == grab_.y)) return;
            moved_ = {moved_.x + p.x - grab_.x, moved_.y + p.y - grab_.y};
            grab_ = p;
            layout(*d);
            d->modalMoved();
        };
        add(*titleBar_);
    }
    if (spec_.scrollLines > 0) {
        bar_ = std::make_unique<ScrollBar>();
        bar_->setClosed(true);
        bar_->onChange = [this](double v) { scrollTo(scrollMax_ - int(std::lround(v))); };  // the maximum at the top
        bar_->setVisible(false);
        add(*bar_);
    }
    if (!spec_.sliderLabel.empty()) {
        spec_.sliderMax = std::max(spec_.sliderMin, spec_.sliderMax);
        spec_.sliderValue = std::clamp(spec_.sliderValue, spec_.sliderMin, spec_.sliderMax);
        slider_ = std::make_unique<Slider>();
        slider_->setRange(spec_.sliderMin, spec_.sliderMax, 1);
        slider_->setProportional(true);  // the thumb shows one value of the range
        slider_->setValue(spec_.sliderValue);
        slider_->onChange = [this](double v) {
            const int k = int(std::lround(v));
            if (k == spec_.sliderValue) return;
            spec_.sliderValue = k;
            repaint();
            if (spec_.onSlide) spec_.onSlide(k);
        };
        add(*slider_);
    }
    for (size_t i = 0; i < spec_.sliders.size(); ++i) {
        Spec::SliderRow& row = spec_.sliders[i];
        row.max = std::max(row.min, row.max);
        row.value = std::clamp(row.value, row.min, row.max);
        auto sl = std::make_unique<Slider>();
        sl->setRange(row.min, row.max, 1);
        sl->setProportional(true);
        sl->setValue(row.value);
        sl->onChange = [this, i](double v) {
            const int k = int(std::lround(v));
            if (k == spec_.sliders[i].value) return;
            spec_.sliders[i].value = k;
            repaint();
        };
        add(*sl);
        rowLine_.push_back(row.line < 0 ? rowLines_ : row.line);
        rowLines_ = std::max(rowLines_, rowLine_.back() + 1);
        rows_.push_back(std::move(sl));
    }
    syncSliders();
    for (size_t i = 0; i < spec_.checks.size(); ++i) {
        auto r = std::make_unique<CheckRow>();
        r->label = spec_.checks[i].label;
        r->on = spec_.checks[i].on;
        r->enabled = spec_.checks[i].enabled;
        r->pressed = [this, i] { flipCheck(i); };
        add(*r);
        checkRows_.push_back(std::move(r));
    }
    for (const Spec::Field& f : spec_.fields) {
        auto t = std::make_unique<TextField>();
        t->setText(f.text);
        t->setLeftAligned(true);
        t->setPassesTab(true);
        t->setMaxChars(f.max > 0 ? f.max : f.chars);
        t->onEnter = [this] { press(spec_.defaultButton); };
        add(*t);
        fields_.push_back(std::move(t));
    }
}

Alert::~Alert() {
    if (Desktop* d = desktop()) {
        d->cancel(frame_);
        d->cancel(lit_);
    }
    // The buttons are destroyed before the widget: detach them first.
    for (auto& b : buttons_) remove(*b);
    for (auto& row : options_)
        for (auto& b : row) remove(*b);
    for (auto& b : tabButtons_) remove(*b);
    if (slider_) remove(*slider_);
    for (auto& r : rows_) remove(*r);
    for (auto& r : checkRows_) remove(*r);
    for (auto& f : fields_) remove(*f);
    for (auto& f : choiceFields_)
        if (f) remove(*f);
    if (choiceBar_) remove(*choiceBar_);
    if (titleBar_) remove(*titleBar_);
}

// Three passes: the content's width (widest of the text, buttons, field, rows and picture, within half the desktop),
// the height of each block from the top (picture, text, tabs, choices, slider, checks, fields, input, buttons), then
// the box centred and every child placed.
void Alert::scrollTo(int first) {
    first = std::clamp(first, 0, scrollMax_);
    if (first == scroll_) return;
    scroll_ = first;
    if (const Desktop* d = desktop()) layout(*d);
    repaint();
}

bool Alert::mouseWheel(const WheelEvent& e) {
    // Over the channel rows scrolled, a row a notch (there only, review of 26/12/2026, N1).
    if (e.dy != 0 && choiceBar_ && choiceBar_->visible() && e.pos.y >= std::floor(choicesTop_) &&
        e.pos.y < choiceBar_->bounds().bottom()) {
        scrollChoicesTo(choiceScroll_ + (e.dy > 0 ? 1 : -1));
        return true;
    }
    if (!bar_ || !bar_->visible() || e.dy == 0) return false;
    scrollTo(scroll_ + (e.dy > 0 ? 3 : -3));  // three lines a notch, as the playlist
    return true;
}

void Alert::layout(const Desktop& d) {
    // The prototype's box is placed at left:50% then re-centred by a translation: its "shrink-to-fit" width never
    // exceeds half of the desktop. As soon as a line wraps, the paragraph takes all of that width.
    // Widths are those of the content: the box adds the margins and its 2 px border on each side (+ 2 × kPadX + 4).
    double maxContent = d.width() / 2.0 - 2 * kPadX - 4;
    if (spec_.maxWidth > 0) maxContent = std::min(maxContent, double(spec_.maxWidth) - 2 * kPadX - 4);
    // The image takes its column at the left: the rest of the content beside it.
    // Not in the prototype's look (its 31 scenes, gemshot), whose alerts have none, nor in a prompt box (Indus,
    // 10/11/2026 23:10).
    iconW_ = alertIconRows(spec_.icon) && !prototypeLook() && !spec_.input ? kIconSide + kIconGap : 0;
    maxContent -= iconW_;
    // A picture wider than that widens the box: its lines may be as wide as the picture (the Information box with its
    // demo on the 1000 px desktop of the compact Player view).
    const bool picture = spec_.picture && spec_.pictureW > 0 && spec_.pictureH > 0 && spec_.pictureScale > 0;
    if (picture) maxContent = std::max(maxContent, double(spec_.pictureW * spec_.pictureScale));
    wrapped_.clear();
    double content = 0;
    bool folded = false;
    // Wraps lines into `out` (nullptr: measured only) and returns how many lines they take.
    const auto wrapInto = [&](const std::vector<Line>& lines, std::vector<Line>* out, std::vector<int>* px) {
        size_t n = 0;
        for (const Line& l : lines) {
            const int chars = int(maxContent / Font::advance(l.px));
            // Translated whole, then cut: the lines kept are drawn as they are.
            const std::string shown = uiString(l.text);
            const RawText raw;
            std::vector<std::string> parts = wrap(shown, chars);
            folded = folded || parts.size() > 1;
            for (std::string& s : parts) {
                content = std::max(content, Font::width(s, l.px));
                if (px) px->push_back(s.empty() ? -1 : l.px);
                if (out) out->push_back({std::move(s), l.px, l.color});
                ++n;
            }
        }
        return n;
    };
    // A long list: the lines after scrollFrom wrapped apart, scrollLines of them shown from scroll_.
    const size_t fixedN = spec_.scrollLines > 0 ? std::min(spec_.scrollFrom, spec_.lines.size()) : spec_.lines.size();
    // The head's lines once wrapped: the scroll bar starts below them (review 22/11/2026, R25).
    const size_t headN =
        wrapInto({spec_.lines.begin(), spec_.lines.begin() + std::ptrdiff_t(fixedN)}, &wrapped_, nullptr);
    std::vector<Line> rest;
    wrapInto({spec_.lines.begin() + std::ptrdiff_t(fixedN), spec_.lines.end()}, &rest, nullptr);
    const bool scrolled = spec_.scrollLines > 0 && int(rest.size()) > spec_.scrollLines;
    scrollMax_ = scrolled ? int(rest.size()) - spec_.scrollLines : 0;
    scroll_ = std::clamp(scroll_, 0, scrollMax_);
    const size_t restFrom = size_t(scroll_), restTo = scrolled ? restFrom + size_t(spec_.scrollLines) : rest.size();
    for (size_t i = restFrom; i < restTo; ++i) wrapped_.push_back(std::move(rest[i]));
    headLines_ = wrapped_.size();
    const double barW = scrolled ? double(ScrollPane::kBar) + 6 : 0;
    // Tabs: every tab measured, the lines of the one shown drawn; the box as tall as the tallest.
    std::vector<std::vector<int>> tabPx(spec_.tabs.size());
    for (size_t t = 0; t < spec_.tabs.size(); ++t)
        wrapInto(spec_.tabs[t].lines, int(t) == tab_ ? &wrapped_ : nullptr, &tabPx[t]);
    if (folded) content = maxContent;
    double tabsRowW = 0;
    for (auto& b : tabButtons_) tabsRowW = std::max(tabsRowW, std::ceil(b->naturalWidth()));
    content = std::max(content, tabsRowW);
    // The content is as wide as its widest part: text, button row, input field, choice rows or picture.
    const double spacing = spec_.input ? kInlineButtonSpacing : kButtonSpacing;
    double row = 0;
    const auto inRow = [&](size_t i) { return int(i) != spec_.cornerButton; };
    size_t rowButtons = 0;
    for (size_t i = 0; i < buttons_.size(); ++i)
        if (inRow(i)) {
            row += std::ceil(buttons_[i]->naturalWidth());
            ++rowButtons;
        }
    row += spacing * double(std::max<size_t>(1, rowButtons) - 1);
    // The corner button on both sides of the centred row, so that they never meet.
    const double cornerW = spec_.cornerButton >= 0 && spec_.cornerButton < int(buttons_.size())
                               ? std::ceil(buttons_[size_t(spec_.cornerButton)]->naturalWidth())
                               : 0;
    content = std::max(content, cornerW > 0 ? row + 2 * (cornerW + spacing) : row);
    if (spec_.input) content = std::max(content, spec_.inputChars * Font::advance(16));
    // Choice rows: column of the labels (with a row's field and its text after it), then the options.
    labelWidth_ = 0;
    for (const Choice& c : spec_.choices) {
        const double fw = c.fieldChars * std::max(4.0, std::round(Font::advance(16)));
        double lead = Font::width(c.label, 16);
        if (c.fieldChars > 0) lead += kLabelGap + fw + kLabelGap + Font::width(c.after, 16);
        labelWidth_ = std::max(labelWidth_, lead);
    }
    // The first rows scrolled: their place among the rows shown.
    const size_t region = std::min(spec_.scrollChoices, options_.size());
    const bool choicesScrolled = choiceBar_ && spec_.choiceRows > 0 && region > size_t(spec_.choiceRows);
    choiceScrollMax_ = choicesScrolled ? int(region) - spec_.choiceRows : 0;
    choiceScroll_ = std::clamp(choiceScroll_, 0, choiceScrollMax_);
    choiceSlot_.assign(options_.size(), 0);
    for (size_t r = 0; r < options_.size(); ++r) {
        if (!choicesScrolled) choiceSlot_[r] = double(r);
        else if (r >= region) choiceSlot_[r] = double(r) - choiceScrollMax_;
        else if (int(r) < choiceScroll_ || int(r) >= choiceScroll_ + spec_.choiceRows) choiceSlot_[r] = -1;
        else choiceSlot_[r] = double(int(r) - choiceScroll_);
    }
    const size_t choicesShown = options_.size() - size_t(choiceScrollMax_);
    double choicesW = 0;
    optionH_ = 0;
    for (auto& r : options_) {
        double w = labelWidth_ + kLabelGap;
        for (size_t i = 0; i < r.size(); ++i) {
            w += std::ceil(r[i]->naturalWidth()) + (i ? kOptionSpacing : 0);
            optionH_ = std::max(optionH_, r[i]->naturalHeight());
        }
        choicesW = std::max(choicesW, w);
    }
    if (choicesScrolled) choicesW += 6 + double(ScrollPane::kBar);
    content = std::max(content, std::ceil(choicesW));
    // Slider row: label, slider, value (as wide as the widest of its texts).
    double sliderW = 0;
    if (slider_) {
        sliderLabelW_ = Font::width(spec_.sliderLabel, 16);
        double valueW = 0;
        {
            const RawText raw;  // numbers
            for (int v : {spec_.sliderMin, spec_.sliderMax}) valueW = std::max(valueW, Font::width(sliderText(v), 16));
        }
        sliderW = sliderLabelW_ + kLabelGap + spec_.sliderWidth + kLabelGap + valueW;
        content = std::max(content, std::ceil(sliderW));
    }
    // More slider rows: one column of labels, of sliders and of values for them all.
    double rowsW = 0;
    if (!rows_.empty()) {
        rowsLabelW_ = rowsSliderW_ = 0;
        double valueW = 0;
        for (const Spec::SliderRow& row : spec_.sliders) {
            rowsLabelW_ = std::max(rowsLabelW_, Font::width(row.label, 16));
            rowsSliderW_ = std::max(rowsSliderW_, double(row.width));
            const RawText raw;  // numbers
            for (int v : {row.min, row.max})
                valueW = std::max(valueW, Font::width(row.text ? row.text(v) : std::to_string(v), 16));
        }
        rowsW = rowsLabelW_ + kLabelGap + rowsSliderW_ + kLabelGap + valueW;
        content = std::max(content, std::ceil(rowsW));
    }
    // Check rows: the box, a space, the widest label.
    double checksW = 0;
    for (const Spec::Check& c : spec_.checks) checksW = std::max(checksW, kCheckBox + kCheckGap + Font::width(c.label, 16));
    content = std::max(content, std::ceil(checksW));
    // Field rows: the column of the labels, a space, the widest field.
    fieldLabelW_ = 0;
    double fieldW = 0;
    for (const Spec::Field& f : spec_.fields) {
        fieldLabelW_ = std::max(fieldLabelW_, Font::width(f.label, 16));
        fieldW = std::max(fieldW, f.chars * std::max(4.0, std::round(Font::advance(16))));
    }
    const double fieldsW = spec_.fields.empty() ? 0 : fieldLabelW_ + kLabelGap + fieldW;
    content = std::max(content, std::ceil(fieldsW));
    // Read-only rows: the column of the labels, a space, the values wrapped in what is left of the width.
    pairLabelW_ = 0;
    for (const Spec::Pair& pr : spec_.pairs) pairLabelW_ = std::max(pairLabelW_, Font::width(pr.label, 16));
    const double pairGap = Font::advance(16);
    pairLines_.clear();
    double pairsW = 0;
    size_t pairRows = 0;
    {
        const RawText raw;  // the values as they are
        const int chars = std::max(8, int((maxContent - pairLabelW_ - pairGap) / Font::advance(16)));
        for (const Spec::Pair& pr : spec_.pairs) {
            pairLines_.push_back(wrapCut(pr.value, chars));
            for (const std::string& s : pairLines_.back())
                pairsW = std::max(pairsW, pairLabelW_ + pairGap + Font::width(s, 16));
            pairRows += pairLines_.back().size();
        }
    }
    content = std::max(content, std::ceil(pairsW));
    if (picture) content = std::max(content, double(spec_.pictureW * spec_.pictureScale));
    content = std::ceil(content);

    // Vertical margins: each paragraph is followed by 16 px; the top margin of .alertbtns (18 px) collapses with that
    // of the preceding paragraph (adjacent margins in CSS: the larger wins).
    const double pictureH = picture ? double(spec_.pictureH * spec_.pictureScale) + kParagraphGap : 0;
    // Lines of 25.6 px; in a box that the desktop does not hold under its menu bar (the Information box with its demo
    // in the compact Player view, Indus, 05/11/2026 04:56), lines 4 px taller than their text, blank lines of
    // half of 25.6 px and margins of 16 px.
    // Tab rows: the buttons from the left of the content, wrapping to its width, then 8 px and a 2 px rule,
    // then 8 px.
    const int tabH = tabButtons_.empty() ? 0 : tabButtons_.front()->naturalHeight();
    std::vector<std::pair<double, int>> tabPlace;  // x from the content's left, row
    {
        double tx = 0;
        int rowN = 0;
        for (auto& b : tabButtons_) {
            const double bw = std::ceil(b->naturalWidth());
            if (tx > 0 && tx + bw > content) {
                tx = 0;
                ++rowN;
            }
            tabPlace.push_back({tx, rowN});
            tx += bw + kOptionSpacing;
        }
        tabsH_ = tabButtons_.empty() ? 0 : double(rowN + 1) * tabH + double(rowN) * 6 + 8 + 2 + 8;
    }
    const auto textHeight = [&, this](bool tight) {
        const auto pitch = [tight](int px) {
            return !tight ? kLineHeight : px < 0 ? kLineHeight / 2 : px + 4;
        };
        lineTops_.clear();
        double y = 0;
        for (size_t i = 0; i < wrapped_.size(); ++i) {
            if (i == headLines_ && !tabButtons_.empty()) {  // 8 px under the last line
                tabsTop_ = y + 8;
                y += 8 + tabsH_;
            }
            lineTops_.push_back(y);
            const Line& l = wrapped_[i];
            y += pitch(l.text.empty() ? -1 : l.px);
        }
        if (!tabButtons_.empty() && wrapped_.size() <= headLines_) {
            tabsTop_ = y;
            y += tabsH_;
        }
        lineTops_.push_back(y);
        // The tallest tab: the box keeps its height from one tab to the next.
        if (!tabButtons_.empty()) {
            double shown = 0, tallest = 0;
            for (size_t t = 0; t < tabPx.size(); ++t) {
                double h = 0;
                for (int px : tabPx[t]) h += pitch(px);
                tallest = std::max(tallest, h);
                if (int(t) == tab_) shown = h;
            }
            y += tallest - shown;
        }
        return wrapped_.empty() && tabButtons_.empty() ? 0 : y + kParagraphGap;
    };
    double textH = textHeight(false);
    // Beside the image, the blocks are at least as tall as it.
    const auto besideIcon = [&] {
        if (iconW_ <= 0) return;
        textH = std::max(textH, double(kIconSide) + kParagraphGap - 0.0);
    };
    besideIcon();
    const double choicesH = options_.empty() ? 0
                                             : double(choicesShown) * optionH_ +
                                                   double(choicesShown - 1) * kChoiceRowGap + kParagraphGap;
    const double sliderH = (slider_ ? kLineHeight + kParagraphGap : 0) +
                           (rows_.empty() ? 0 : rowLines_ * kLineHeight + kParagraphGap);
    const double inputH = spec_.input ? kLineHeight + kParagraphGap : 0;
    const double checksH = checkRows_.empty() ? 0 : double(checkRows_.size()) * kCheckRowH + kParagraphGap;
    const int fieldH = fields_.empty() ? 0 : int(std::ceil(fields_.front()->naturalHeight()));
    const double fieldsH = fields_.empty() ? 0
                                           : double(fields_.size()) * fieldH +
                                                 double(fields_.size() - 1) * kFieldRowGap + kParagraphGap;
    const double pairsH = pairRows ? double(pairRows) * kPairPitch + kParagraphGap : 0;
    const int buttonH = buttons_.empty() ? 0 : buttons_.front()->naturalHeight();
    const double above = pictureH + textH + pairsH + choicesH + sliderH + checksH + fieldsH + inputH;
    double buttonsGap = 0;
    if (!buttons_.empty() && !spec_.input) buttonsGap = above > 0 ? kButtonsGap - kParagraphGap : kButtonsGap;
    // Height: border, margin, the blocks, the buttons (without buttons, the last 16 px paragraph margin is dropped),
    // margin, border. The box is centred horizontally and its centre placed at 38 % of the desktop's height.
    const double w = content + iconW_ + 2 * kPadX + 4 + barW;
    // The title bar takes the place of the margin above the blocks: 6 px under it, as in a window.
    const double titleH = titleBar_ ? TitleBar::kHeight : 0;
    const auto padTop = [&] { return titleBar_ ? 6.0 : double(padY_); };
    padY_ = kPadY;
    const auto height = [&] {
        return 2 + titleH + padTop() + pictureH + textH + pairsH + choicesH + sliderH + checksH + fieldsH + inputH +
               (buttons_.empty() ? (above > 0 ? -kParagraphGap : 0) : buttonsGap + buttonH) + padY_ + 2;
    };
    if (height() > d.height() - 2 * MenuBar::height()) {
        textH = textHeight(true);
        besideIcon();
        padY_ = kTightPadY;
    }
    const double h = height();
    // A box too tall for that (the Information box with its demo) is centred so that its top stays visible.
    double x = std::max(0.0, d.width() / 2.0 - w / 2);  // a box wider than the desktop: its left edge shown
    double y = d.height() * 0.38 - h / 2;
    if (y < 0) y = std::max(0.0, (d.height() - h) / 2);
    // Its top under the menu bar when it fits (the title bar of the Information box).
    if (h + MenuBar::height() <= d.height()) y = std::max(y, double(MenuBar::height()));
    // Moved by a drag: within the desktop, its top under the menu bar when it fits.
    if (moved_.x != 0 || moved_.y != 0) {
        const double nx = std::clamp(x + moved_.x, 0.0, std::max(0.0, d.width() - w));
        const double top = h + MenuBar::height() <= d.height() ? double(MenuBar::height()) : 0.0;
        const double ny = std::clamp(y + moved_.y, std::min(top, y), std::max(std::min(top, y), d.height() - h));
        moved_ = {int(std::lround(nx - x)), int(std::lround(ny - y))};
        x = nx;
        y = ny;
    }
    setBox({x, y, w, h});
    if (titleBar_) titleBar_->setBox({x + 2, y + 2, w - 4, titleH});
    pictureTop_ = y + 2 + titleH + padTop();
    textTop_ = pictureTop_ + pictureH;
    for (size_t i = 0; i < tabButtons_.size(); ++i) {
        const double bw = std::ceil(tabButtons_[i]->naturalWidth());
        tabButtons_[i]->setBox({x + 2 + kPadX + iconW_ + tabPlace[i].first,
                                textTop_ + tabsTop_ + double(tabPlace[i].second) * (tabH + 6), bw, double(tabH)});
    }
    if (bar_) {  // at the right of the scrolled lines
        bar_->setVisible(scrolled);
        if (scrolled && lineTops_.size() > headN + size_t(spec_.scrollLines)) {
            const double top = textTop_ + lineTops_[headN], bottom = textTop_ + lineTops_[headN + size_t(spec_.scrollLines)];
            bar_->setBox({x + w - 2 - kPadX - double(ScrollPane::kBar), top, double(ScrollPane::kBar), bottom - top});
            bar_->setRange(0, scrollMax_, 1);
            bar_->setPage(spec_.scrollLines, spec_.scrollLines);
            bar_->setValue(scrollMax_ - scroll_);
        }
    }
    pairsTop_ = textTop_ + textH;
    pairsX_ = x + 2 + kPadX + iconW_ + std::floor((content - pairsW) / 2);
    choicesTop_ = pairsTop_ + pairsH;
    choicesX_ = x + 2 + kPadX + iconW_ + std::floor((content - choicesW) / 2);
    for (size_t r = 0; r < options_.size(); ++r) {
        const bool shown = choiceShown(r);
        double ox = choicesX_ + labelWidth_ + kLabelGap;
        const double oy = choicesTop_ + std::max(0.0, choiceSlot_[r]) * (optionH_ + kChoiceRowGap);
        for (auto& b : options_[r]) {
            const double bw = std::ceil(b->naturalWidth());
            b->setBox({ox, oy, bw, double(optionH_)});
            b->setVisible(shown);
            ox += bw + kOptionSpacing;
        }
        if (TextField* f = choiceFields_[r].get()) {
            const Choice& c = spec_.choices[r];
            const double fw = c.fieldChars * std::max(4.0, std::round(Font::advance(16)));
            const double fh = std::ceil(f->naturalHeight());
            f->setBox({choicesX_ + Font::width(c.label, 16) + kLabelGap, oy + std::floor((optionH_ - fh) / 2), fw, fh});
            f->setVisible(shown);
        }
    }
    if (choiceBar_) {  // at the right of the scrolled rows
        choiceBar_->setVisible(choicesScrolled);
        if (choicesScrolled) {
            const double bh = spec_.choiceRows * optionH_ + (spec_.choiceRows - 1) * kChoiceRowGap;
            choiceBar_->setBox({choicesX_ + choicesW - double(ScrollPane::kBar), choicesTop_, double(ScrollPane::kBar), bh});
            choiceBar_->setRange(0, choiceScrollMax_, 1);
            choiceBar_->setPage(spec_.choiceRows, std::max(1, spec_.choiceRows - 1));
            choiceBar_->setValue(choiceScrollMax_ - choiceScroll_);
        }
    }
    sliderTop_ = choicesTop_ + choicesH;
    if (slider_) {
        sliderX_ = x + 2 + kPadX + iconW_ + std::floor((content - sliderW) / 2);
        const double sx = sliderX_ + sliderLabelW_ + kLabelGap;
        slider_->setBox({sx, sliderTop_ + std::floor((kLineHeight - Slider::kThumb) / 2), double(spec_.sliderWidth),
                         double(Slider::kThumb)});
    }
    rowsTop_ = sliderTop_ + (slider_ ? kLineHeight + kParagraphGap : 0);
    rowsX_ = x + 2 + kPadX + iconW_ + std::floor((content - rowsW) / 2);
    for (size_t i = 0; i < rows_.size(); ++i)
        rows_[i]->setBox({rowsX_ + rowsLabelW_ + kLabelGap,
                          rowsTop_ + rowLine_[i] * kLineHeight + std::floor((kLineHeight - Slider::kThumb) / 2),
                          double(spec_.sliders[i].width), double(Slider::kThumb)});
    checksTop_ = sliderTop_ + sliderH;
    checksX_ = x + 2 + kPadX + iconW_ + std::floor((content - checksW) / 2);
    for (size_t i = 0; i < checkRows_.size(); ++i)
        checkRows_[i]->setBox({checksX_, checksTop_ + double(i) * kCheckRowH, std::ceil(checksW), double(kCheckRowH)});
    fieldsTop_ = checksTop_ + checksH;
    fieldsX_ = x + 2 + kPadX + iconW_ + std::floor((content - fieldsW) / 2);
    for (size_t i = 0; i < fields_.size(); ++i) {
        const double fw = spec_.fields[i].chars * std::max(4.0, std::round(Font::advance(16)));
        fields_[i]->setBox({fieldsX_ + fieldLabelW_ + kLabelGap, fieldsTop_ + double(i) * (fieldH + kFieldRowGap), fw,
                            double(fieldH)});
    }
    inputTop_ = fieldsTop_ + fieldsH;
    // Button row centred in the content, each button rounded up to whole pixels; beside an image, in the column of the
    // text at its right, as GEM's alerts have it (Indus, 12/11/2026 00:55).
    double bx = x + 2 + kPadX + iconW_ + (content - row) / 2;
    const double by = inputTop_ + inputH + buttonsGap;
    for (size_t i = 0; i < buttons_.size(); ++i) {
        const double bw = std::ceil(buttons_[i]->naturalWidth());
        if (!inRow(i)) {  // at the bottom right, in the margin of the box
            buttons_[i]->setBox({x + w - 2 - kCornerGap - bw, by, bw, double(buttonH)});
            continue;
        }
        buttons_[i]->setBox({bx, by, bw, double(buttonH)});
        bx += bw + spacing;
    }
}

// Frame, then the form_alert image, the picture, the lines of text and the labels of the rows; the buttons, option
// buttons, slider, check rows and fields are children and paint themselves.
void Alert::paint(Painter& p) {
    WindowFrame::paint(p);
    const Box& b = box();
    const double contentX = b.x + 2 + kPadX + iconW_, contentW = b.w - 4 - 2 * kPadX - iconW_;
    if (const auto* rows = alertIconRows(spec_.icon); rows && iconW_ > 0) {
        const Rect ir = iconRect();
        for (int j = 0; j < kAlertIconSize; ++j)
            for (int i = 0; i < kAlertIconSize; ++i) {
                const char c = (*rows)[size_t(j)][i];
                if (c == '#' || c == 'o')
                    p.fill({ir.x + i * kIconZoom, ir.y + j * kIconZoom, kIconZoom, kIconZoom},
                           c == '#' ? colors::kBlack : colors::kWhite);
            }
    }
    if (const Rect pr = pictureRect(); !pr.empty()) {
        const int k = spec_.pictureScale;
        if (spec_.animate) {
            p.image(pr, spec_.picture, spec_.pictureW, spec_.pictureH);
        } else {
            for (int j = 0; j < spec_.pictureH; ++j)
                for (int i = 0; i < spec_.pictureW; ++i) {
                    const Color c = spec_.picture[size_t(j * spec_.pictureW + i)];
                    if (c >> 24) p.fill({pr.x + i * k, pr.y + j * k, k, k}, c);
                }
        }
    }
    for (size_t i = 0; i < wrapped_.size(); ++i) {
        const RawText raw;  // translated before being cut
        const Line& l = wrapped_[i];
        const double lineTop = textTop_ + lineTops_[i];
        // The last line above the tabs: its own pitch, without the tab rows.
        const double pitch = lineTops_[i + 1] - lineTops_[i] - (i + 1 == headLines_ && !tabButtons_.empty() ? 8 + tabsH_ : 0);
        // 25.6 px line: the baseline of the 16 px font is 4.8 + 13 px from the top (on a 16 px line: 13 px).
        const int baseline = snap(lineTop + (pitch - 16) / 2 + Font::ascent(16));
        // Beside an image, aligned left as in GEM's alerts; otherwise centred.
        const double x = iconW_ > 0 ? contentX : contentX + (contentW - Font::width(l.text, l.px)) / 2;
        p.textAt(l.text, x, baseline, l.px, l.color);
    }
    {  // read-only rows
        double rowTop = pairsTop_;
        for (size_t i = 0; i < spec_.pairs.size() && i < pairLines_.size(); ++i) {
            const int baseline = snap(rowTop + (kPairPitch - 16) / 2.0 + Font::ascent(16));
            p.textAt(spec_.pairs[i].label, pairsX_ + pairLabelW_ - Font::width(spec_.pairs[i].label, 16), baseline, 16,
                     colors::kBlack);
            const RawText raw;
            for (const std::string& s : pairLines_[i]) {
                p.textAt(s, pairsX_ + pairLabelW_ + Font::advance(16),
                         snap(rowTop + (kPairPitch - 16) / 2.0 + Font::ascent(16)), 16, colors::kBlack);
                rowTop += kPairPitch;
            }
        }
    }
    if (!tabButtons_.empty())  // the rule under the tabs
        p.fill({int(contentX), int(textTop_ + tabsTop_ + tabsH_ - 10), int(contentW), 2}, colors::kBlack);
    for (size_t r = 0; r < spec_.choices.size() && r < options_.size(); ++r) {
        if (!choiceShown(r)) continue;  // scrolled out
        const double rowTop = choicesTop_ + choiceSlot_[r] * (optionH_ + kChoiceRowGap);
        const int baseline = snap(rowTop + (optionH_ - 16) / 2.0 + Font::ascent(16));
        const Choice& c = spec_.choices[r];
        p.textAt(c.label, choicesX_, baseline, 16, colors::kBlack);
        if (const TextField* f = choiceFields_[r].get(); f && !c.after.empty())
            p.textAt(c.after, f->bounds().right() + kLabelGap, baseline, 16, colors::kBlack);
    }
    if (slider_) {
        const int baseline = snap(sliderTop_ + (kLineHeight - 16) / 2 + Font::ascent(16));
        p.textAt(spec_.sliderLabel, sliderX_, baseline, 16, colors::kBlack);
        const RawText raw;  // numbers
        p.textAt(sliderText(spec_.sliderValue), sliderX_ + sliderLabelW_ + kLabelGap + spec_.sliderWidth + kLabelGap,
                 baseline, 16, colors::kBlack);
    }
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (!rows_[i]->visible()) continue;
        const Spec::SliderRow& row = spec_.sliders[i];
        const int baseline = snap(rowsTop_ + rowLine_[i] * kLineHeight + (kLineHeight - 16) / 2 + Font::ascent(16));
        p.textAt(row.label, rowsX_ + rowsLabelW_ - Font::width(row.label, 16), baseline, 16, colors::kBlack);
        const RawText raw;  // numbers
        p.textAt(row.text ? row.text(row.value) : std::to_string(row.value),
                 rowsX_ + rowsLabelW_ + kLabelGap + rowsSliderW_ + kLabelGap, baseline, 16, colors::kBlack);
    }
    for (size_t i = 0; i < fields_.size(); ++i) {
        const Rect fr = fields_[i]->bounds();
        const int baseline = snap(fr.y + (fr.h - 16) / 2.0 + Font::ascent(16));
        p.textAt(spec_.fields[i].label, fieldsX_ + fieldLabelW_ - Font::width(spec_.fields[i].label, 16), baseline, 16,
                 colors::kBlack);
    }
    // Input field, centred: underscores at the free positions counted from the right, the text right-aligned, the
    // text cursor at the right edge (typing only adds at the end).
    if (spec_.input) {
        const RawText raw;  // typed by the user
        const double cw = Font::advance(16);
        const double fw = spec_.inputChars * cw;
        const double fx = contentX + (contentW - fw) / 2;
        const double top = inputTop_ + (kLineHeight - 16) / 2;
        // A text longer than the field shows its last characters, the cursor staying at the right edge.
        std::string shown = spec_.inputText;
        int typed = Font::length(shown);
        if (typed > spec_.inputChars) {
            size_t i = shown.size();
            for (int k = 0; k < spec_.inputChars && i > 0;) {
                --i;
                if ((uint8_t(shown[i]) & 0xC0) != 0x80) ++k;  // first byte of a UTF-8 character
            }
            shown.erase(0, i);
            typed = spec_.inputChars;
        }
        const Rect field = Box{fx, top, fw, 16}.snapped();
        for (int k = typed; k < spec_.inputChars; ++k) {
            const int a = snap(fx + fw - (k + 1) * cw);
            p.fill({a, field.bottom() - 3, int(cw) - 1, 2}, colors::kBlack);
        }
        p.text(shown, fx + fw - typed * cw, top, 16, colors::kBlack);
        p.fill({field.right() - 1, field.y, 1, field.h}, colors::kBlack);  // text cursor
    }
}

Rect Alert::iconRect() const noexcept {
    if (iconW_ <= 0) return {};
    const Box& b = box();
    // As in GEM: at the left, in the middle of the box's height (Indus, 10/11/2026 23:03).
    return {snap(b.x + 2 + kPadX), snap(b.y + (b.h - kIconSide) / 2), kIconSide, kIconSide};
}

Rect Alert::pictureRect() const noexcept {
    if (!spec_.picture || spec_.pictureW <= 0 || spec_.pictureH <= 0 || spec_.pictureScale <= 0) return {};
    const Box& b = box();
    const double contentX = b.x + 2 + kPadX + iconW_, contentW = b.w - 4 - 2 * kPadX - iconW_;
    const int k = spec_.pictureScale;
    return {snap(contentX + (contentW - spec_.pictureW * k) / 2), snap(pictureTop_), spec_.pictureW * k,
            spec_.pictureH * k};
}

// Once a tick: the timer of 1 ms falls due at the next one, whatever the host's rate.
void Alert::nextFrame() {
    Desktop* d = desktop();
    if (!d) return;
    if (spec_.animate(d->now())) repaint(pictureRect());
    frame_ = d->after(1, [this] { nextFrame(); });
}

// Every key is taken (a modal box keeps the keyboard); in a prompt box, printable ASCII and Backspace edit the text.
bool Alert::keyDown(const KeyEvent& e) {
    if (e.key == Key::Tab && (!fields_.empty() || std::any_of(choiceFields_.begin(), choiceFields_.end(),
                                                              [](const auto& f) { return f != nullptr; }))) {
        focusField(e.mods.shift ? -1 : 1);
        return true;
    }
    if (e.key == Key::Tab) {
        moveFocus(e.mods.shift ? -1 : 1);
        return true;
    }
    if (e.key == Key::Enter) {
        press(spec_.enterOnFocus && focus_ >= 0 ? focus_ : spec_.defaultButton);
        return true;
    }
    if (slider_ && (e.key == Key::Left || e.key == Key::Right)) {
        slider_->input(spec_.sliderValue + (e.key == Key::Right ? 1 : -1));
        return true;
    }
    if (e.key == Key::Escape) {
        finish(spec_.escapeButton);
        return true;
    }
    if (spec_.input) {
        const RawText raw;
        if (e.key == Key::Backspace && !spec_.inputText.empty()) {
            // Last UTF-8 character.
            size_t n = spec_.inputText.size() - 1;
            while (n > 0 && (uint8_t(spec_.inputText[n]) & 0xC0) == 0x80) --n;
            spec_.inputText.resize(n);
            repaint();
        } else if (e.key == Key::Character && e.ch >= 0x20 && e.ch < 0x7F &&
                   (spec_.inputMax < 0 ||
                    Font::length(spec_.inputText) < (spec_.inputMax > 0 ? spec_.inputMax : spec_.inputChars))) {
            spec_.inputText += char(e.ch);
            repaint();
        }
    }
    return true;
}

void Alert::moveFocus(int dir) {
    // gemConfirm: Tab, with or without Shift, moves from one button to the next; gemPrompt: field, Cancel, OK (the
    // browser's cycle, kept inside the box since it keeps the keyboard).
    const int n = int(buttons_.size());
    if (n == 0) return;
    // Prompt box: n + 1 stops, the field (-1) then the buttons; shifted by one to cycle in 0..n, then back.
    if (spec_.input) focus_ = (focus_ + 1 + dir + n + 1) % (n + 1) - 1;
    else if (focus_ < 0) focus_ = dir > 0 ? 0 : n - 1;
    else focus_ = (focus_ + dir + n) % n;
    ring_ = true;
    repaint();
}

void Alert::paintOver(Painter& p) {
    // Chromium's focus ring (outline:auto): it rounds the corners of the button's border by one pixel, in black and
    // white.
    if (!focusRing()) return;
    const Rect r = buttons_[size_t(focus_)]->bounds();
    for (const Point c : {Point{r.x, r.y}, Point{r.right() - 1, r.y}, Point{r.x, r.bottom() - 1},
                          Point{r.right() - 1, r.bottom() - 1}})
        p.fill({c.x, c.y, 1, 1}, colors::kWhite);
}

void Alert::pick(size_t row, int index) {
    if (row >= options_.size()) return;
    picks_[row] = index;
    showPick(row);
    syncSliders();
    if (spec_.onPick) spec_.onPick(row, index);
}

void Alert::syncSliders() {
    for (size_t i = 0; i < rows_.size(); ++i) {
        const Spec::SliderRow& row = spec_.sliders[i];
        const bool shown = row.choice < 0 ||
                           (size_t(row.choice) < picks_.size() && picks_[size_t(row.choice)] == row.option);
        if (rows_[i]->visible() == shown) continue;
        rows_[i]->setVisible(shown);
        repaint();
    }
}

// The pick of a row shown: its button in reverse video, or a pop-up row's option as its text.
void Alert::showPick(size_t row) {
    const int index = picks_[row];
    if (row < spec_.choices.size() && spec_.choices[row].popup) {
        const auto& o = spec_.choices[row].options;
        if (!options_[row].empty() && index >= 0 && index < int(o.size())) {
            options_[row][0]->setText(o[size_t(index)]);
            options_[row][0]->repaint();
        }
        return;
    }
    for (size_t i = 0; i < options_[row].size(); ++i) options_[row][i]->setOn(int(i) == index);
}

void Alert::setButtonEnabled(size_t i, bool on) {
    if (i >= buttons_.size() || buttons_[i]->enabled() == on) return;
    buttons_[i]->setEnabled(on);
    buttons_[i]->repaint();
}

void Alert::setButtonTip(size_t i, std::string tip) {
    if (i < buttons_.size()) buttons_[i]->setTip(std::move(tip));
}

void Alert::press(int button) {
    if (button >= 0 && button < int(buttons_.size()) && !buttons_[size_t(button)]->enabled()) return;
    if (button == spec_.actionButton && spec_.action && button >= 0 && button < int(buttons_.size())) {
        const bool lit = spec_.action(result());
        buttons_[size_t(button)]->setOn(lit);
        if (spec_.actionIcon)
            buttons_[size_t(button)]->setIcon(lit && spec_.actionIconOn ? spec_.actionIconOn : spec_.actionIcon);
        repaint();
        return;
    }
    finish(button);
}

void Alert::syncAction() {
    Button& b = *buttons_[size_t(spec_.actionButton)];
    const bool lit = spec_.actionLit();
    if (b.on() == lit) return;
    b.setOn(lit);
    if (spec_.actionIcon) b.setIcon(lit && spec_.actionIconOn ? spec_.actionIconOn : spec_.actionIcon);
    repaint();
}

std::string Alert::result() const {
    return slider_ && !spec_.input ? std::to_string(spec_.sliderValue) : spec_.inputText;
}

// Results and callbacks are moved out first: closeModal destroys the box, and the callback may open another one.
void Alert::finish(int button) {
    Done done = std::move(done_);
    Picked picked = std::move(picked_);
    const std::string input = result();
    const std::vector<int> picks = picks_;
    Filled filled = std::move(filled_);
    Result res;
    res.button = button;
    res.picks = picks_;
    res.tabPicks = tabPicks_;
    if (!res.tabPicks.empty()) res.tabPicks[size_t(tab_)] = picks_;
    for (auto& r : checkRows_) res.checks.push_back(r->on);
    for (auto& f : fields_) res.fields.push_back(f->text());
    for (auto& f : choiceFields_) res.choiceTexts.push_back(f ? f->text() : std::string());
    for (const Spec::SliderRow& row : spec_.sliders) res.sliders.push_back(row.value);
    Desktop* d = desktop();
    if (d) d->closeModal(*this);  // destroys the box
    if (done) done(button, input);
    if (picked) picked(button, picks);
    if (filled) filled(res);
}

}  // namespace stym::gemui
